# SPDX-License-Identifier: CC0-1.0
#
# 1.2: BlocksDS Makefile (based on the BlocksDS rom_arm9_only template). Build from the "Wonderful Toolchain Shell" with `make`.
# The devkitPro Makefile is kept as Makefile.devkitpro (`make -f Makefile.devkitpro` from the devkitPro shell) until the migration
# is confirmed.

export BLOCKSDS			?= /opt/blocksds/core
export BLOCKSDSEXT		?= /opt/blocksds/external
export WONDERFUL_TOOLCHAIN	?= /opt/wonderful
ARM_NONE_EABI_PATH	?= $(WONDERFUL_TOOLCHAIN)/toolchain/gcc-arm-none-eabi/bin/

# User config
# ===========

# The .nds is named after the project folder, as before
NAME		:= $(notdir $(CURDIR))

# Banner (Twilight Menu++ / flashcart menus): 32x32 icon and three lines of text. BlocksDS ndstool needs real transparency (alpha)
# and at most 15 opaque colours: icon.png is icon.bmp (tools/mkicon.py) with its colour 0 (magenta) made transparent
GAME_TITLE	:= Minecraft DS
GAME_SUBTITLE	:= Eaglercraft Beta 1.7.3
GAME_AUTHOR	:= Nintendo DS Edition
GAME_ICON	:= icon.png

SOURCEDIR	:= source
GFXDIR		:= graphics
# Everything in nitrofiles/ goes inside the .nds (NitroFS, read as nitro:/...): music and the full-screen images (gfx/)
NITROFSDIR	:= nitrofiles

# Extra defines from the command line, e.g. `make EXTRA=-DMC_NO_ITCM`
DEFINES		:= $(EXTRA)

# ARM7 core with DSWiFi (1.2: local multiplayer) and the libnds sound (the game does not use Maxmod).
# 1.2: built here from arm7/ (BlocksDS's default core) without DSWiFi's DSi-mode driver (arm7/source/twl_stubs.c): with the stock
# arm7_dswifi.elf TWiLight Menu++ hangs on white screens in DSi mode. `make ARM7_STOCK=1` uses the stock core again.
ifeq ($(ARM7_STOCK),1)
ARM7ELF		:= $(BLOCKSDS)/sys/arm7/main_core/arm7_dswifi.elf
else
ARM7ELF		:= build/arm7/arm7.elf
endif

# DSWiFi without the IP stack: local multiplayer only (smaller)
LIBS		:= -ldswifi9_noip -lnds9
LIBDIRS		:= $(BLOCKSDS)/libs/dswifi \
		   $(BLOCKSDS)/libs/libnds

# Build artifacts
# ---------------

BUILDDIR	:= build
ELF		:= $(BUILDDIR)/$(NAME).elf
MAP		:= $(BUILDDIR)/$(NAME).map
ROM		:= $(NAME).nds

# Tools
# -----

PREFIX		:= $(ARM_NONE_EABI_PATH)arm-none-eabi-
CC		:= $(PREFIX)gcc
CXX		:= $(PREFIX)g++
LD		:= $(PREFIX)g++
GRIT		:= $(BLOCKSDS)/tools/grit/grit
NDSTOOL		:= $(BLOCKSDS)/tools/ndstool/ndstool

ifeq ($(VERBOSE),1)
V		:=
else
V		:= @
endif

# alphakey (tools/alphakey.c) turns the transparency of the atlases into magenta FF00FF before grit. On Windows the prebuilt
# tools/alphakey.exe is used; on Linux and macOS it is built once with the system compiler.
HOST_OS := $(shell uname -s)
ifneq (,$(findstring MINGW,$(HOST_OS))$(findstring MSYS,$(HOST_OS))$(findstring CYGWIN,$(HOST_OS)))
ALPHAKEY := tools/alphakey.exe
else
ALPHAKEY := tools/alphakey
endif
HOSTCC := $(shell command -v cc 2>/dev/null || command -v gcc 2>/dev/null || command -v clang 2>/dev/null)

# Source files (one level only, as before)
# ----------------------------------------

SOURCES_CPP	:= $(wildcard $(SOURCEDIR)/*.cpp)
SOURCES_C	:= $(wildcard $(SOURCEDIR)/*.c)
PNG_ALL		:= $(notdir $(basename $(wildcard $(GFXDIR)/*.png)))
# Atlases with transparency: alphakey first, then grit with -gT FF00FF (their .grit files), palette index 0 = transparent
PNG_KEYED	:= terrain items arrows icons
PNG_PLAIN	:= $(filter-out $(PNG_KEYED),$(PNG_ALL))

GFX_C		:= $(addprefix $(BUILDDIR)/gfx/,$(addsuffix .c,$(PNG_ALL)))
GFX_H		:= $(addprefix $(BUILDDIR)/gfx/,$(addsuffix .h,$(PNG_ALL)))
GFX_O		:= $(addprefix $(BUILDDIR)/gfx/,$(addsuffix .o,$(PNG_ALL)))

# 1.1: full-screen images (menus, inventories, logos, panorama) are not compiled into the program: graphics/nitro/<name>.png (with
# its <name>.grit) becomes nitrofiles/gfx/<name>.img.bin + <name>.pal.bin inside the .nds; ScreenImage reads them while shown.
NITROGFX_PNG	:= $(wildcard $(GFXDIR)/nitro/*.png)
NITROGFX_BIN	:= $(patsubst $(GFXDIR)/nitro/%.png,$(NITROFSDIR)/gfx/%.img.bin,$(NITROGFX_PNG))

OBJS_SRC	:= $(patsubst $(SOURCEDIR)/%.cpp,$(BUILDDIR)/obj/%.o,$(SOURCES_CPP)) \
		   $(patsubst $(SOURCEDIR)/%.c,$(BUILDDIR)/obj/%.o,$(SOURCES_C))
OBJS		:= $(GFX_O) $(OBJS_SRC)
DEPS		:= $(OBJS_SRC:.o=.d)

# Compiler and linker flags
# -------------------------

# PICOLIBC_INTEGER_PRINTF_SCANF: integer-only printf / scanf (picolibc has no iprintf; the game prints no floats). Smaller code.
DEFINES		+= -D__NDS__ -D__BLOCKSDS__ -DARM9 -DPICOLIBC_INTEGER_PRINTF_SCANF

ARCH		:= -mthumb -mcpu=arm946e-s+nofp

SPECS		:= $(BLOCKSDS)/sys/crts/ds_arm9.specs

INCLUDEFLAGS	:= -I$(BUILDDIR)/gfx $(foreach path,$(LIBDIRS),-I$(path)/include)
LIBDIRSFLAGS	:= $(foreach path,$(LIBDIRS),-L$(path)/lib)

CFLAGS		:= -g -Wall $(INCLUDEFLAGS) $(DEFINES) $(ARCH) -O2 -fomit-frame-pointer -ffast-math \
		   -ffunction-sections -fdata-sections -specs=$(SPECS)

CXXFLAGS	:= $(CFLAGS) -fno-rtti -fno-exceptions -fno-threadsafe-statics -std=gnu++11 \
		   -include $(SOURCEDIR)/BlocksCompat.h

LDFLAGS		:= $(ARCH) $(LIBDIRSFLAGS) -Wl,-Map,$(MAP) -Wl,--gc-sections $(DEFINES) \
		   -Wl,--start-group $(LIBS) -lstdc++ -lc -Wl,--end-group -specs=$(SPECS)

# The 4 MB of main RAM are nearly full: code that does not run in the hot loop (menus, screens, redstone, saving) is built with -Os
SMALL		:= CraftingScreen InventoryScreen MenuFont TextKeyboard NewWorldMenu Options PauseScreen SettingsMenu SubScreenMenu \
		   TopScreenMenu WorldSelectMenu GameOverScreen MenuPanorama SignManager WorldSave Profiler Governor Furnace ChestStore \
		   Redstone Pistons NoteBlocks TntManager Dispenser Projectiles MinecartManager BoatManager PaintingManager PartialBlocks \
		   Music TexturePack TexturePackMenu Skins MapTexture PumpkinBlur Minimap DebugMenu InfoOverlay \
		   Net LocalMultiplayerMenu JoinMenu
$(addprefix $(BUILDDIR)/obj/,$(addsuffix .o,$(SMALL))): CXXFLAGS += -Os

# Targets
# -------

.PHONY: all clean

all: $(ROM)

$(ROM): $(ELF) $(ARM7ELF) $(NITROGFX_BIN) $(GAME_ICON)
	@echo "  NDSTOOL $@"
	$(V)$(NDSTOOL) -c $@ -7 $(ARM7ELF) -9 $(ELF) \
		-b $(GAME_ICON) "$(GAME_TITLE);$(GAME_SUBTITLE);$(GAME_AUTHOR)" \
		-d $(NITROFSDIR)

# 1.2: the ARM7 core (same flags and libraries as BlocksDS's sys/arm7/main_core with USE_DSWIFI=1)
ARM7_SRC	:= $(wildcard arm7/source/*.c)
ARM7_OBJS	:= $(patsubst arm7/source/%.c,build/arm7/%.o,$(ARM7_SRC))
ARM7_SPECS	:= $(BLOCKSDS)/sys/crts/ds_arm7.specs
ARM7_CFLAGS	:= -std=gnu17 -Wall -O2 -mthumb -mcpu=arm7tdmi -ffunction-sections -fdata-sections \
		   -DUSE_DSWIFI=1 -DPICOLIBC_LONG_LONG_PRINTF_SCANF \
		   -I$(BLOCKSDS)/libs/libnds/include -I$(BLOCKSDS)/libs/dswifi/include -specs=$(ARM7_SPECS)
ARM7_LDFLAGS	:= -mthumb -mcpu=arm7tdmi -L$(BLOCKSDS)/libs/libnds/lib -L$(BLOCKSDS)/libs/dswifi/lib -Wl,-Map,build/arm7/arm7.map \
		   -Wl,--start-group -lnds7 -ldswifi7 -lc -Wl,--end-group -specs=$(ARM7_SPECS)

build/arm7/%.o: arm7/source/%.c
	@echo "  CC7     $<"
	@mkdir -p $(@D)
	$(V)$(CC) $(ARM7_CFLAGS) -c -o $@ $<

build/arm7/arm7.elf: $(ARM7_OBJS)
	@echo "  LD7     $@"
	$(V)$(CC) -o $@ $(ARM7_OBJS) $(ARM7_LDFLAGS)

$(ELF): $(OBJS)
	@echo "  LD      $@"
	$(V)$(LD) -o $@ $(OBJS) $(LDFLAGS)

clean:
	@echo "  CLEAN"
	$(V)rm -rf $(BUILDDIR) $(ROM) $(NAME).elf $(NITROFSDIR)/gfx

# Rules
# -----

$(BUILDDIR)/obj/%.o: $(SOURCEDIR)/%.cpp | $(GFX_H)
	@echo "  CXX     $<"
	@mkdir -p $(@D)
	$(V)$(CXX) $(CXXFLAGS) -MMD -MP -c -o $@ $<

$(BUILDDIR)/obj/%.o: $(SOURCEDIR)/%.c | $(GFX_H)
	@echo "  CC      $<"
	@mkdir -p $(@D)
	$(V)$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

$(addprefix $(BUILDDIR)/gfx/,$(addsuffix .c,$(PNG_PLAIN))): $(BUILDDIR)/gfx/%.c: $(GFXDIR)/%.png $(GFXDIR)/%.grit
	@echo "  GRIT    $<"
	@mkdir -p $(@D)
	$(V)$(GRIT) $< -ftc -W1 -o$(BUILDDIR)/gfx/$*

$(addprefix $(BUILDDIR)/gfx/,$(addsuffix .c,$(PNG_KEYED))): $(BUILDDIR)/gfx/%.c: $(GFXDIR)/%.png $(GFXDIR)/%.grit | $(ALPHAKEY)
	@echo "  GRIT    $< (alphakey)"
	@mkdir -p $(@D)
	$(V)$(ALPHAKEY) $< $(BUILDDIR)/gfx/$*_keyed.png
	$(V)cp $(GFXDIR)/$*.grit $(BUILDDIR)/gfx/$*_keyed.grit
	$(V)$(GRIT) $(BUILDDIR)/gfx/$*_keyed.png -ftc -W1 -o$(BUILDDIR)/gfx/$*

# grit writes the .h together with the .c
$(GFX_H): $(BUILDDIR)/gfx/%.h: $(BUILDDIR)/gfx/%.c ;

$(GFX_O): $(BUILDDIR)/gfx/%.o: $(BUILDDIR)/gfx/%.c
	@echo "  CC      $(notdir $<)"
	$(V)$(CC) $(CFLAGS) -c -o $@ $<

$(NITROFSDIR)/gfx/%.img.bin: $(GFXDIR)/nitro/%.png $(GFXDIR)/nitro/%.grit
	@echo "  GRIT    $< -> nitro:/gfx/$*"
	@mkdir -p $(NITROFSDIR)/gfx
	$(V)$(GRIT) $< -ftb -fh! -o$(NITROFSDIR)/gfx/$*

# built only if missing (order-only prerequisite)
tools/alphakey: | tools/alphakey.c
	@echo "  HOSTCC  alphakey"
	@[ -n "$(HOSTCC)" ] || { echo "No host C compiler found: install gcc/clang, or build tools/alphakey.c by hand"; exit 1; }
	$(V)$(HOSTCC) -O2 -o $@ tools/alphakey.c -lm

-include $(DEPS)
