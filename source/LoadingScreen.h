#ifndef LOADINGSCREEN_H
#define LOADINGSCREEN_H

// 1.1: port of LoadingScreenRenderer: the menu dirt (0x404040) on both screens; on the top one the title ("Generating level", "Loading level",
// "Entering the Nether"...), "Building terrain" and the 100 x 2 progress bar (grey, green 0x80FF80 for the part done).
class LoadingScreen {
public:
    static void show(const char* title = "Loading level");
    static void progress(int percent);   // 0..100: redraws only the bar, straight in VRAM, while the loading screen is still up
    static void showTopDirtOnly();       // the top screen behind the inventory: just the dirt
};

#endif
