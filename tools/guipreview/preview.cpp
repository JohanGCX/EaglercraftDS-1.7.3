#include <nds.h>
#include <stdio.h>
#include <string.h>
#include "SubScreenMenu.h"
#include "PauseScreen.h"
#include "GameOverScreen.h"
#include "WorldSelectMenu.h"
#include "NewWorldMenu.h"
#include "SettingsMenu.h"
#include "DebugMenu.h"
#include "BetaGui.h"
#include "Options.h"
#include "Controls.h"
#include "TexturePackMenu.h"
#include "TexturePack.h"
#include "Skins.h"
#include "char.h"
#include "WorldSave.h"
#include "TextKeyboard.h"
touchPosition g_touch;
namespace Sound { void uiClick() {} }
// a fake world list for WorldSelectMenu
static const char* kNames[] = { "New World", "", "Castle build", "Redstone tests", "Nether trip" };
static const unsigned kTimes[] = { 1764500000u, 0u, 1764520000u, 1764400000u, 1764510000u };
bool WorldSave::worldSlotExists(int n) { return n >= 1 && n <= 5; }
bool WorldSave::readWorldName(int n, char* o, int c) { snprintf(o, c, "%s", kNames[n - 1]); return o[0] != 0; }
unsigned int WorldSave::readLastPlayed(int n) { return kTimes[n - 1]; }
void WorldSave::writeWorldName(int, const char*) {}
void WorldSave::getWorldFolderPath(int n, char* o) { sprintf(o, "world%d", n); }
void WorldSave::deleteWorld(const char*) {}
int WorldSave::findFreeWorldSlot() { return 6; }
// char.png (work/char.bin from run.sh: 4096 indices + 256 RGB15), a fake pack and skin list
unsigned int charBitmap[1024] = {};
unsigned short charPal[256] = {};
static const char* kPacks[][3] = { {"Faithful 32x.zip", "Faithful 32x32", "by Vattic"}, {"SphaxPureBDcraft.zip", "Sphax PureBDcraft", "BDcraft.net"},
    {"Painterly.zip", "Painterly Pack", ""}, {"Misa.zip", "Misa's Realistic", "A second line that is long"} };
static const char* s_activePack = "Faithful 32x.zip";
int TexturePack::scan(Entry* out, int) { for (int i = 0; i < 4; i++) { strcpy(out[i].name, kPacks[i][0]); strcpy(out[i].title, kPacks[i][1]); strcpy(out[i].desc, kPacks[i][2]); } return 4; }
const char* TexturePack::activeName() { return s_activePack; }
bool TexturePack::apply(const char*) { return true; }
const char* TexturePack::lastError() { return ""; }
bool TexturePack::loadIcon(const char*, unsigned short*) { return false; }
static const char* kSkins[] = { "alex", "herobrine", "notch", "steve_classic", "zombie_skin", "creeper_guy", "knight", "pirate", "ninja", "robot", "astronaut", "chef" };
int Skins::scan(TexturePack::Entry* out, int) { for (int i = 0; i < 12; i++) { strcpy(out[i].name, kSkins[i]); strcpy(out[i].title, kSkins[i]); out[i].desc[0] = 0; } return 12; }
const char* Skins::activeName() { return ""; }
bool Skins::apply(const char*) { return true; }
const char* Skins::lastError() { return ""; }
static Options::Data s_opt = {};
Options::Data& Options::get() { return s_opt; }
bool Options::save() { return true; }
u16 Controls::getKey(int, Action a) { static const u16 K[13] = { KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_A, KEY_R, KEY_L, KEY_B, KEY_Y, 0, 0, 0, 0 }; return K[a]; }
const char* Controls::keyName(u16 k) { switch (k) { case KEY_A: return "A"; case KEY_B: return "B"; case KEY_Y: return "Y"; case KEY_L: return "L"; case KEY_R: return "R"; case KEY_UP: return "UP"; case KEY_DOWN: return "DOWN"; case KEY_LEFT: return "LEFT"; case KEY_RIGHT: return "RIGHT"; default: return "none"; } }
bool Controls::save() { return true; }
void Controls::resetProfile(int) {}
void Controls::bind(int, Action, u16) {}
void Controls::cycle(int, Action, int) {}
bool Controls::isBindable(u32, u16&) { return false; }

bool TextKeyboard::edit(const char*, char*, int, bool, bool) { return false; }
static u16 fb[256 * 256];
static const char* s_name = "out";
namespace ScreenImage { u16* backBuffer() { return fb; }
int presentSub16() {
    char p[64]; snprintf(p, sizeof p, "%s.ppm", s_name); FILE* f = fopen(p, "wb"); fprintf(f, "P6 256 192 255\n");
    for (int i = 0; i < 256 * 192; i++) { u16 c = fb[i]; unsigned char rgb[3] = { (unsigned char)((c & 31) << 3), (unsigned char)(((c >> 5) & 31) << 3), (unsigned char)(((c >> 10) & 31) << 3) }; fwrite(rgb, 1, 3, f); }
    fclose(f); return 0; } }
int main() {
    { FILE* f = fopen("char.bin", "rb"); if (f) { fread((void*)charBitmap, 1, 4096, f); fread((void*)charPal, 2, 256, f); fclose(f); } }
    s_name = "mainmenu"; SubScreenMenu::init(false);
    s_name = "mainmenu_sel"; SubScreenMenu::update(KEY_DOWN); SubScreenMenu::update(KEY_DOWN);
    s_name = "pause"; PauseScreen::show();
    s_name = "gameover"; GameOverScreen::show();
    s_name = "worlds"; WorldSelectMenu::init();
    g_touch.px = 100; g_touch.py = 40 + 36; WorldSelectMenu::update(KEY_TOUCH, KEY_TOUCH); WorldSelectMenu::update(0, 0);
    s_name = "worlds_scroll"; g_touch.py = 120; WorldSelectMenu::update(KEY_TOUCH, KEY_TOUCH); g_touch.py = 70; WorldSelectMenu::update(0, KEY_TOUCH); WorldSelectMenu::update(0, 0);
    s_name = "delete"; WorldSelectMenu::update(KEY_DOWN, 0); WorldSelectMenu::update(KEY_DOWN, 0); WorldSelectMenu::update(KEY_A, 0);
    s_name = "rename"; WorldSelectMenu::update(KEY_B, 0); g_touch.px = 100; g_touch.py = 50; WorldSelectMenu::update(KEY_TOUCH, KEY_TOUCH); WorldSelectMenu::update(0, 0);
    g_touch.px = 20; g_touch.py = 170; WorldSelectMenu::update(KEY_TOUCH, KEY_TOUCH);
    s_name = "worlds2"; WorldSelectMenu::update(KEY_B, 0);
    s_name = "newworld"; NewWorldMenu::open();
    s_name = "newworld_sel"; NewWorldMenu::update(KEY_DOWN); NewWorldMenu::update(KEY_DOWN);
    s_opt.music = true; s_opt.musicVolume = 3; s_opt.sound = true; s_opt.lookSensitivity = 10; s_opt.difficulty = 2; s_opt.musicWait = 1; s_opt.autoJump = true;
    s_opt.chunkMode = 1; s_opt.fog = true; s_opt.frameRate30 = true; s_opt.guiScale = 1; s_opt.particles = true; s_opt.inventoryMap = true;
    BetaGui::setPadMode(false);
    s_name = "options"; SettingsMenu::open();
    s_name = "options_sel"; SettingsMenu::update(KEY_DOWN, 0); SettingsMenu::update(KEY_DOWN, 0);
    s_name = "video"; SettingsMenu::update(KEY_DOWN, 0); SettingsMenu::update(KEY_DOWN, 0); SettingsMenu::update(KEY_A, 0);
    s_name = "video_hint"; SettingsMenu::update(KEY_DOWN, 0);
    s_name = "controls"; SettingsMenu::update(KEY_B, 0); SettingsMenu::update(KEY_RIGHT, 0); SettingsMenu::update(KEY_A, 0);
    s_name = "game"; SettingsMenu::update(KEY_B, 0); SettingsMenu::update(KEY_DOWN, 0); SettingsMenu::update(KEY_LEFT, 0); SettingsMenu::update(KEY_A, 0);
    s_name = "debug"; SettingsMenu::update(KEY_B, 0); SettingsMenu::update(KEY_RIGHT, 0); SettingsMenu::update(KEY_A, 0); SettingsMenu::update(KEY_DOWN, 0); SettingsMenu::update(KEY_DOWN, 0); SettingsMenu::update(KEY_DOWN, 0); SettingsMenu::update(KEY_RIGHT, 0);
    s_name = "debugmenu"; { DebugMenu::State st = { true, true, false }; s_opt.pseudoCreative = true; s_opt.fpsCoords = true; DebugMenu::open(st); s_opt.pseudoCreative = false; }
    s_name = "packs"; TexturePackMenu::open(false);
    s_name = "skins"; TexturePackMenu::open(true);
    s_name = "skins_pad"; TexturePackMenu::update(KEY_DOWN, 0); TexturePackMenu::update(KEY_DOWN, 0);
    return 0;
}
