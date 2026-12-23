#include "SettingsMenu.h"
#include "BetaGui.h"
#include "ScreenImage.h"
#include "Options.h"
#include "TextKeyboard.h"
#include "Controls.h"
#include "Sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

using namespace BetaGui;

// Every button of every screen has one id
enum {
    DONE,
    // Options (GuiOptions: music, sound, sensitivity, difficulty; then the submenus)
    O_MUSIC, O_SOUND, O_SENS, O_DIFF, O_WAIT, O_AUTOJUMP, O_VIDEO, O_CONTROLS, O_GAME, O_DEBUG,
    // Video Settings
    V_CHUNK, V_RENDER, V_FOG, V_LOD, V_FRAME, V_GUI, V_PART, V_BOB,
    // Game Settings
    G_SEEDMODE, G_SEED, G_CLOCK, G_MAP, G_MINIMAP,
    // Debug Options
    D_CHEST, D_SPIKES, D_INFO, D_KEYS, D_MOBS, D_TERRAIN, D_FPS60, D_CREATIVE, D_KEEPINV, D_LRJUMP,
    // Controls (C_MCPE before C_ACTION: every id from C_ACTION on is a key binding)
    C_MCPE, C_MODE, C_RESET, C_ACTION,   // C_ACTION + Controls::Action
    ID_COUNT = C_ACTION + Controls::COUNT
};

enum View { VIEW_OPTIONS, VIEW_VIDEO, VIEW_CONTROLS, VIEW_GAME, VIEW_DEBUG };

const int MAX_BUTTONS = 20;
Button s_btn[MAX_BUTTONS];
char s_lbl[MAX_BUTTONS][32];
Screen s_screen = {s_btn, 0, -1, BG_DIRT, nullptr, false};
View s_view = VIEW_OPTIONS;
int s_hint = -1;          // the option whose explanation is shown (the pad selection, or the last one touched)
int s_dragging = -1;      // slider index followed by the stylus
int s_listening = -1;     // Controls: the action waiting for its new button

// GuiOptions.initGui: GuiSmallButton(width / 2 - 155 + i % 2 * 160, height / 6 + 24 * (i >> 1)) 150 wide; here 124 wide, 128 apart
void add(int id, int x, int y, int w, int h, unsigned char kind = 0) {
    const int i = s_screen.count++;
    Button& b = s_btn[i];
    b.id = id; b.x = (short)x; b.y = (short)y; b.w = (short)w; b.h = (short)h;
    b.label = s_lbl[i]; b.enabled = true; b.kind = kind; b.value = 0; b.steps = 0;
    s_lbl[i][0] = 0;
}
void addGrid(int id, int i, int y0, unsigned char kind = 0) { add(id, W / 2 - 126 + (i % 2) * 128, y0 + 24 * (i >> 1), 124, 20, kind); }
void addDone() { add(DONE, W / 2 - 100, H - 28, 200, 20); }

const char* onOff(bool b) { return b ? "ON" : "OFF"; }

const char* actionLabel(int a) {   // key.* style names
    static const char* const N[Controls::COUNT] = { "Forward", "Back", "Left", "Right", "Jump", "Break", "Place", "Sneak", "3rd Person",
                                                    "Look Left", "Look Right", "Look Up", "Look Down" };
    return N[a];
}

// The text, the slider position and whether the button can be used, from the options as they are now (GameSettings.getKeyBinding)
void refreshButton(Button& b, char* t) {
    const Options::Data& o = Options::get();
    const int mode = o.controlMode == 1 ? 1 : 0;
    static const char* const DIFF[4] = { "Peaceful", "Easy", "Normal", "Hard" };
    static const char* const VOL[6] = { "25%", "50%", "75%", "100%", "150%", "200%" };
    static const char* const WAIT[3] = { "Fast", "Normal", "Long" };
    static const char* const CHUNK[3] = { "Fast", "DS", "DSi" };
    static const char* const LOD[3] = { "Blocks", "Stretched", "OFF" };
    const int n = 32;
    switch (b.id) {
        case DONE: snprintf(t, n, "Done"); break;
        case O_MUSIC:   // options.music: 0 = OFF; then the six volume steps
            b.steps = 7;
            b.value = o.music ? 1 + (o.musicVolume <= 5 ? o.musicVolume : 3) : 0;
            if (b.value == 0) snprintf(t, n, "Music: OFF"); else snprintf(t, n, "Music: %s", VOL[b.value - 1]);
            break;
        case O_SOUND: snprintf(t, n, "Sound: %s", onOff(o.sound)); break;
        case O_SENS: {   // options.sensitivity: *yawn* at the lowest, HYPERSPEED!!! at the highest
            const int v = o.lookSensitivity < 1 ? 1 : o.lookSensitivity > 20 ? 20 : o.lookSensitivity;
            b.steps = 20;
            b.value = (short)(v - 1);
            if (v == 1) snprintf(t, n, "Sensitivity: *yawn*");
            else if (v == 20) snprintf(t, n, "HYPERSPEED!!!");
            else snprintf(t, n, "Sensitivity: %d%%", v * 10);
            break;
        }
        case O_DIFF: snprintf(t, n, "Difficulty: %s", DIFF[o.difficulty & 3]); break;
        case O_WAIT: snprintf(t, n, "Music Wait: %s", WAIT[o.musicWait <= 2 ? o.musicWait : 1]); break;
        case O_AUTOJUMP: snprintf(t, n, "Auto Jump: %s", onOff(o.autoJump)); break;
        case O_VIDEO: snprintf(t, n, "Video Settings..."); break;
        case O_CONTROLS: snprintf(t, n, "Controls..."); break;
        case O_GAME: snprintf(t, n, "Game Settings..."); break;
        case O_DEBUG: snprintf(t, n, "Debug Options..."); break;
        case V_CHUNK: snprintf(t, n, "Chunk Mode: %s", CHUNK[o.chunkMode <= 2 ? o.chunkMode : 1]); b.enabled = !Options::presetActive(); break;   // 1.2: fixed in multiplayer
        case V_RENDER: snprintf(t, n, "Render: %s", o.renderQuality == 1 ? "Smart" : "Max"); b.enabled = true; break;   // 1.2: this console's drawing only
        case V_FOG: snprintf(t, n, "Fog: %s", onOff(o.fog)); break;
        case V_LOD: snprintf(t, n, "LOD Walls: %s", LOD[o.lodWalls <= 2 ? o.lodWalls : 0]); b.enabled = true; break;
        case V_FRAME: snprintf(t, n, "Frame Rate: %s", o.fps60 ? "60 FPS" : o.frameRate30 ? "30 FPS" : "20 FPS"); b.enabled = !o.fps60; break;
        case V_GUI: snprintf(t, n, "GUI Scale: %s", o.guiScale == 0 ? "Small" : o.guiScale == 2 ? "Normal" : o.guiScale == 3 ? "Large" : "Auto"); break;
        case V_PART: snprintf(t, n, "Particles: %s", onOff(o.particles)); break;
        case V_BOB: snprintf(t, n, "View Bobbing: %s", onOff(o.viewBobbing)); break;   // 1.2: options.viewBobbing
        case D_LRJUMP: snprintf(t, n, "L+R Jump: %s", onOff(o.lrJump)); break;
        case G_SEEDMODE: snprintf(t, n, "Default Seed: %s", o.seedMode == 1 ? "Custom" : "Random"); break;
        case G_SEED:
            if (o.customSeedSet) snprintf(t, n, "Custom Seed: %u", o.customSeed); else snprintf(t, n, "Custom Seed: none");
            break;
        case G_CLOCK: snprintf(t, n, "Live Icons: %s", onOff(o.clockCompassInvUpdate)); break;
        case G_MAP: snprintf(t, n, "Inventory Map: %s", onOff(o.inventoryMap)); break;
        case G_MINIMAP: snprintf(t, n, "Minimap: %s", onOff(o.minimap)); break;
        case D_CHEST: snprintf(t, n, "Debug Chests: %s", onOff(o.debugLargeChest)); break;
        case D_SPIKES: snprintf(t, n, "Spikes Log: %s", onOff(o.spikeLog));
#ifdef MC_EMULATOR
            b.enabled = false;   // emulator edition: no SD card to write spikes.txt to
#endif
            break;
        case D_INFO: snprintf(t, n, "Debug Info: %s", o.debugCoordsOnly ? "Coords" : "Full"); break;
        case D_KEYS: snprintf(t, n, "Debug Keys: %s", onOff(o.debugScreenOptions)); break;
        case D_MOBS: snprintf(t, n, "Old Mob Limit: %s", onOff(o.oldMobSpawnLimit)); break;
        case D_TERRAIN: snprintf(t, n, "Terrain Gen: %s", o.terrainChoice == 1 ? "Retro" : o.terrainChoice == 2 ? "Instant" : o.terrainChoice == 3 ? "Superflat" : "Standard"); break;
        case D_FPS60: snprintf(t, n, "60 FPS: %s", onOff(o.fps60)); break;
        case D_CREATIVE: snprintf(t, n, "Pseudo-Creative: %s", onOff(o.pseudoCreative)); b.enabled = !Options::guestLocked(); break;   // 1.2: a guest needs OP
        case D_KEEPINV: snprintf(t, n, "Keep Inventory: %s", onOff(o.keepInventory)); b.enabled = !Options::guestActive(); break;     // 1.2: the host's rule
        case C_MCPE: snprintf(t, n, "%s", onOff(o.mcpeTouch)); break;   // 1.1.2: both modes
        case C_MODE: snprintf(t, n, "Mode: %s", mode == 1 ? "XYBA" : "Normal"); break;
        case C_RESET: snprintf(t, n, "Reset Profile"); break;
        default: {   // GuiControls: the key, between "> <" while it waits for the new one
            const int a = b.id - C_ACTION;
            const char* k = Controls::keyName(Controls::getKey(mode, (Controls::Action)a));
            if (s_listening == a) snprintf(t, n, "> %s <", k); else snprintf(t, n, "%s", k);
            break;
        }
    }
}

// What each option does (the console menu's notes), under the buttons
const char* hintFor(int id) {
    switch (id) {
        case V_CHUNK: return "Render distance: Fast 3x3 chunks,\nDS 5x5, DSi (DSi only) radius 5.\nChanges without reloading.";
        case V_RENDER: return "Max: full chunks only.\nSmart: LOD far away,\nadapts to the frame rate.";
        case V_LOD: return "Walls of the far terrain: blocks,\nstretched (cheaper) or off.";
        case V_FRAME: return "3D at 30 or 20 FPS\n(the game logic is always 20 Hz).";
        case V_GUI: return "Hearts, armor and bubbles:\n9, 12, 15 or 18 (Auto) pixels.";
        case V_FOG: return "Fog at the edge of the\nrender distance.";
        case G_SEEDMODE: return "Random, or the custom seed\nfor new worlds with no seed.";
        case G_SEED: return "The seed new worlds use when\nDefault Seed is Custom.";
        case G_CLOCK: return "Compass and clock animate in\nthe hotbar and inventory too.";
        case G_MAP: return "New worlds start with a map\nin the last hotbar slot.";
        case G_MINIMAP: return "The map around you in the touch\nzone. The map item stays blank.";
        case D_CHEST: return "New worlds start with two chests\nof every block and item.";
        case D_SPIKES: return "Slow frames (30 ms+) are saved\nto /mcdsefiles/spikes.txt";
        case D_INFO: return "Show Console (debug menu): all the\ndata, or the coordinates only.";
        case D_KEYS: return "On the debug screen: B day/night,\nY rain, X damage (peaceful only).";
        case D_MOBS: return "ON: the old mob limits (twice\nas many mobs, slower).";
        case D_TERRAIN: return "NEW worlds: Retro (old plateaus),\nStandard, Instant (gentle hills,\nfast) or Superflat.";
        case D_FPS60: return "3D drawn every frame when there\nis time (DSi). Chunks generate\nslower. Replaces Frame Rate.";
        case D_CREATIVE: return "Fly (double jump), no damage,\nnothing is used up, breaking\nwithout drops, throw deletes.";
        case D_KEEPINV: return "On death nothing is dropped:\nyou respawn with the same\ninventory and armor.";
        case D_LRJUMP: return "Experimental: L and R held\ntogether jump (and neither\nbreaks nor places meanwhile).";
        case V_BOB: return "The camera and the hand sway\nwhile walking.";
        case C_MODE: return "Normal: touch camera.\nXYBA: camera on the buttons.";
        default: return "";
    }
}

const char* title() {
    switch (s_view) {
        case VIEW_VIDEO: return "Video Settings";
        case VIEW_CONTROLS: return "Controls";
        case VIEW_GAME: return "Game Settings";
        case VIEW_DEBUG: return "Debug Options";
        default: return "Options";
    }
}

void redraw() {
    for (int i = 0; i < s_screen.count; i++) refreshButton(s_btn[i], s_lbl[i]);
    if (s_screen.sel >= 0) s_hint = s_btn[s_screen.sel].id;
    u16* fb = ScreenImage::backBuffer();
    fillBackground(fb, BG_DIRT);
    drawCenteredString(fb, title(), W / 2, s_view == VIEW_CONTROLS ? 4 : 8, 0xFFFFFF);
    drawButtons(fb, s_screen);
    if (s_view == VIEW_CONTROLS) {   // GuiControls.drawScreen: the action's name right of its key
        for (int i = 0; i < s_screen.count; i++) {
            const Button& b = s_btn[i];
            if (b.id >= C_ACTION) drawString(fb, actionLabel(b.id - C_ACTION), b.x + b.w + 4, b.y + (b.h - 8) / 2, 0xFFFFFF);
            else if (b.id == C_MCPE) drawString(fb, "MCPE Touch", b.x + b.w + 4, b.y + (b.h - 8) / 2, 0xFFFFFF);
        }
    }
    if (s_view != VIEW_OPTIONS && s_hint >= 0) {
        const char* h = hintFor(s_hint);
        int y = s_view == VIEW_CONTROLS ? -100 : s_view == VIEW_GAME ? 100 : 124;
        char line[48];
        while (*h && y > 0) {
            int n = 0;
            while (h[n] && h[n] != '\n' && n < 47) { line[n] = h[n]; n++; }
            line[n] = 0;
            drawCenteredString(fb, line, W / 2, y, 0x808080);
            h += n;
            if (*h == '\n') h++;
            y += 10;
        }
    }
    present();
}

void build(View v) {
    s_view = v;
    s_screen.count = 0;
    s_screen.sel = -1;
    s_hint = -1;
    s_dragging = -1;
    s_listening = -1;
    if (v == VIEW_OPTIONS) {
        addGrid(O_MUSIC, 0, 24, 2); addGrid(O_SOUND, 1, 24);
        addGrid(O_SENS, 2, 24, 2);  addGrid(O_DIFF, 3, 24);
        addGrid(O_WAIT, 4, 24);     addGrid(O_AUTOJUMP, 5, 24);
        addGrid(O_VIDEO, 0, 102);   addGrid(O_CONTROLS, 1, 102);   // GuiOptions: Video Settings... and Controls... below a gap
        addGrid(O_GAME, 2, 102);    addGrid(O_DEBUG, 3, 102);
    } else if (v == VIEW_VIDEO) {
        addGrid(V_CHUNK, 0, 24); addGrid(V_RENDER, 1, 24); addGrid(V_LOD, 2, 24); addGrid(V_FOG, 3, 24);
        addGrid(V_FRAME, 4, 24); addGrid(V_GUI, 5, 24); addGrid(V_PART, 6, 24); addGrid(V_BOB, 7, 24);
    } else if (v == VIEW_GAME) {
        addGrid(G_SEEDMODE, 0, 24); addGrid(G_SEED, 1, 24); addGrid(G_CLOCK, 2, 24); addGrid(G_MAP, 3, 24); addGrid(G_MINIMAP, 4, 24);
    } else if (v == VIEW_DEBUG) {
        // 1.1: no "Debug Keys" any more: day / night, rain and damage are buttons of the in-game debug menu
        addGrid(D_CHEST, 0, 24); addGrid(D_SPIKES, 1, 24); addGrid(D_INFO, 2, 24); addGrid(D_MOBS, 3, 24);
        // 1.2: no "Terrain Gen" any more: it is the World Type button of Create New World (same options.dat byte 24)
        addGrid(D_FPS60, 4, 24); addGrid(D_CREATIVE, 5, 24); addGrid(D_KEEPINV, 6, 24); addGrid(D_LRJUMP, 7, 24);
    } else {   // GuiControls: two columns of a 70-wide key button with the action's name after it; here 44 wide and 16 high, 18 apart
        add(C_MODE, W / 2 - 126, 16, 124, 18);
        add(C_RESET, W / 2 + 2, 16, 124, 18);
        for (int a = 0; a < Controls::COUNT; a++) add(C_ACTION + a, W / 2 - 126 + (a % 2) * 128, 38 + 18 * (a >> 1), 44, 16);
        add(C_MCPE, W / 2 + 2, 38 + 18 * (Controls::COUNT >> 1), 44, 16);   // 1.1.1: the free place under Look Up
    }
    addDone();
    if (s_view == VIEW_CONTROLS) s_btn[s_screen.count - 1].y = H - 24;
    if (padMode()) s_screen.sel = 0;
}

void openView(View v, int selectId = -1) {
    build(v);
    if (selectId >= 0 && padMode()) for (int i = 0; i < s_screen.count; i++) if (s_btn[i].id == selectId) s_screen.sel = i;
    redraw();
}

void cycle(int& v, int count, int dir) { v = (v + count + dir) % count; }

// One step of an option: dir +1 forward (a touch, A, R), -1 back (L). Sliders clamp with L / R and wrap with A (set = -2).
void change(int id, int dir, bool wrap) {
    Options::Data& o = Options::get();
    switch (id) {
        case O_MUSIC: {
            int v = o.music ? 1 + (o.musicVolume <= 5 ? o.musicVolume : 3) : 0;
            v += dir;
            if (v > 6) v = wrap ? 0 : 6;
            if (v < 0) v = 0;
            o.music = v > 0;
            if (v > 0) o.musicVolume = (unsigned char)(v - 1);
            break;
        }
        case O_SENS: {
            int v = o.lookSensitivity + dir;
            if (v > 20) v = wrap ? 1 : 20;
            if (v < 1) v = 1;
            o.lookSensitivity = (unsigned char)v;
            break;
        }
        case O_SOUND: o.sound = !o.sound; break;
        case O_DIFF: { int d = o.difficulty & 3; cycle(d, 4, dir); o.difficulty = (unsigned char)d; break; }
        case O_WAIT: { int w = o.musicWait > 2 ? 1 : o.musicWait; cycle(w, 3, dir); o.musicWait = (unsigned char)w; break; }
        case O_AUTOJUMP: o.autoJump = !o.autoJump; break;
        case V_CHUNK: {   // fast -> ds -> dsi (dsi only on a DSi); in game it applies when the options close, without a reload
            const int top = isDSiMode() ? 2 : 1;
            int m = o.chunkMode > top ? top : o.chunkMode;
            cycle(m, top + 1, dir);
            o.chunkMode = (unsigned char)m;
            break;
        }
        case V_RENDER: o.renderQuality = o.renderQuality == 1 ? 0 : 1; break;
        case V_FOG: o.fog = !o.fog; break;
        case V_LOD: { int w = o.lodWalls > 2 ? 0 : o.lodWalls; cycle(w, 3, dir); o.lodWalls = (unsigned char)w; break; }
        case V_FRAME: o.frameRate30 = !o.frameRate30; break;
        case V_GUI: {   // Small -> Normal -> Large -> Auto (values 0, 2, 3, 1: 0 and 1 keep their 1.0.x / early 1.1 meaning)
            static const unsigned char ORDER[4] = { 0, 2, 3, 1 };
            int k = 3;
            for (int i = 0; i < 4; i++) if (ORDER[i] == o.guiScale) k = i;
            cycle(k, 4, dir);
            o.guiScale = ORDER[k];
            break;
        }
        case V_PART: o.particles = !o.particles; break;
        case V_BOB: o.viewBobbing = !o.viewBobbing; break;
        case D_LRJUMP: o.lrJump = !o.lrJump; break;
        case G_SEEDMODE: o.seedMode = o.seedMode == 1 ? 0 : 1; break;
        case G_CLOCK: o.clockCompassInvUpdate = !o.clockCompassInvUpdate; break;
        case G_MAP: o.inventoryMap = !o.inventoryMap; break;
        case G_MINIMAP: o.minimap = !o.minimap; break;
        case D_CHEST: o.debugLargeChest = !o.debugLargeChest; break;
        case D_SPIKES: o.spikeLog = !o.spikeLog; break;
        case D_INFO: o.debugCoordsOnly = !o.debugCoordsOnly; break;
        case D_KEYS: o.debugScreenOptions = !o.debugScreenOptions; break;
        case D_MOBS: o.oldMobSpawnLimit = !o.oldMobSpawnLimit; break;
        case D_TERRAIN: {   // 1.2: Retro -> Standard -> Instant -> Superflat
            static const unsigned char ORDER[4] = { 1, 0, 2, 3 };
            int k = 1;
            for (int i = 0; i < 4; i++) if (ORDER[i] == o.terrainChoice) k = i;
            cycle(k, 4, dir);
            o.terrainChoice = ORDER[k];
            break;
        }
        case D_FPS60: o.fps60 = !o.fps60; break;
        case D_CREATIVE: if (!Options::guestLocked()) o.pseudoCreative = !o.pseudoCreative; break;
        case D_KEEPINV: if (!Options::guestActive()) o.keepInventory = !o.keepInventory; break;
        case C_MCPE:
            o.mcpeTouch = !o.mcpeTouch;
            // 1.1.2: in xyba the touch zone was the jump; with MCPE Touch it is the camera, so Jump gets SELECT if it has no button
            if (o.mcpeTouch && o.controlMode == 1 && Controls::getKey(1, Controls::JUMP) == 0) { Controls::bind(1, Controls::JUMP, KEY_SELECT); Controls::save(); }
            break;
        case C_MODE: o.controlMode = o.controlMode == 1 ? 0 : 1; break;   // the active profile (and how the touch screen behaves)
        default:
            if (id >= C_ACTION) {   // L / R cycle the action's key without waiting for one
                Controls::cycle(o.controlMode == 1 ? 1 : 0, (Controls::Action)(id - C_ACTION), dir);
                Controls::save();
            }
            return;
    }
    Options::save();
}

// A button pressed (touch or A). true = leave the options.
bool press(int id) {
    s_hint = id;
    if (id == DONE) {
        if (s_view == VIEW_OPTIONS) return true;
        const View from = s_view;
        openView(VIEW_OPTIONS, from == VIEW_VIDEO ? O_VIDEO : from == VIEW_CONTROLS ? O_CONTROLS : from == VIEW_GAME ? O_GAME : O_DEBUG);
        return false;
    }
    if (id == O_VIDEO) { openView(VIEW_VIDEO); return false; }
    if (id == O_CONTROLS) { openView(VIEW_CONTROLS); return false; }
    if (id == O_GAME) { openView(VIEW_GAME); return false; }
    if (id == O_DEBUG) { openView(VIEW_DEBUG); return false; }
    if (id == G_SEED) {   // the numeric keyboard; empty = no custom seed
        Options::Data& o = Options::get();
        char buf[12] = "";
        if (o.customSeedSet) snprintf(buf, sizeof(buf), "%u", o.customSeed);
        if (TextKeyboard::edit("Custom default seed", buf, 9, true)) {
            o.customSeedSet = buf[0] != 0;
            o.customSeed = buf[0] ? (unsigned int)strtoul(buf, nullptr, 10) : 0;
            Options::save();
        }
        redraw();
        return false;
    }
    if (id == C_RESET) { Controls::resetProfile(Options::get().controlMode == 1 ? 1 : 0); Controls::save(); redraw(); return false; }
    if (id >= C_ACTION) { s_listening = id - C_ACTION; redraw(); return false; }
    change(id, 1, true);
    redraw();
    return false;
}

int indexOf(int id) { for (int i = 0; i < s_screen.count; i++) if (s_btn[i].id == id) return i; return -1; }

void setSlider(int i, int value) {   // GuiSlider.mousePressed / mouseDragged: the option follows the stylus
    Button& b = s_btn[i];
    Options::Data& o = Options::get();
    if (b.id == O_MUSIC) { o.music = value > 0; if (value > 0) o.musicVolume = (unsigned char)(value - 1); }
    else if (b.id == O_SENS) o.lookSensitivity = (unsigned char)(value + 1);
    Options::save();
}

}  // namespace

void SettingsMenu::open() {
    openView(VIEW_OPTIONS);
}

bool SettingsMenu::update(u32 keysDown, u32 keysHeld) {
    if (s_listening >= 0) {   // GuiControls.keyTyped: the next button pressed is the action's new one; a touch cancels
        u16 k;
        if (keysDown & KEY_TOUCH) { Sound::uiClick(); s_listening = -1; redraw(); }
        else if (Controls::isBindable(keysDown, k)) {
            Controls::bind(Options::get().controlMode == 1 ? 1 : 0, (Controls::Action)s_listening, k);
            Controls::save();
            s_listening = -1;
            redraw();
        }
        return false;
    }
    if (s_dragging >= 0) {   // a slider follows the stylus until it is lifted
        if (!(keysHeld & KEY_TOUCH)) { s_dragging = -1; return false; }
        touchPosition t;
        touchRead(&t);
        const int v = sliderValueAt(s_btn[s_dragging], t.px);
        if (v != s_btn[s_dragging].value) { setSlider(s_dragging, v); redraw(); }
        return false;
    }
    if (keysDown & KEY_B) {
        Sound::uiClick();
        return press(DONE);
    }
    if ((keysDown & (KEY_L | KEY_R)) && s_screen.sel >= 0 && s_btn[s_screen.sel].enabled) {   // L / R: the selected option back / forward
        Sound::uiClick();
        change(s_btn[s_screen.sel].id, (keysDown & KEY_L) ? -1 : 1, false);
        redraw();
        return false;
    }
    const int id = BetaGui::update(s_screen, keysDown, redraw);
    if (id < 0) return false;
    const int i = indexOf(id);
    if (i >= 0 && s_btn[i].kind == 2) {
        s_hint = id;
        if (keysDown & KEY_TOUCH) {
            touchPosition t;
            touchRead(&t);
            setSlider(i, sliderValueAt(s_btn[i], t.px));
            s_dragging = i;
        } else {
            change(id, 1, true);   // A: one step up, wrapping
        }
        redraw();
        return false;
    }
    return press(id);
}
