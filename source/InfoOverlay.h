#ifndef INFOOVERLAY_H
#define INFOOVERLAY_H

// 1.1: "FPS & Coords" (debug menu): the Beta's F3 text in the top-left corner of the top screen, in the Beta font with its shadow. It is a 16-bit
// bitmap layer (BG3, VRAM bank B, transparent where bit 15 is clear) over the 3D, like the title logo over the panorama: no polygons and no
// texture memory. The text is redrawn only when it changes (the frame rate once a second, the coordinates when they move).
namespace InfoOverlay {
    // Every main-loop iteration while playing. drewFrame: this iteration drew the 3D. (x, y, z): the coordinates to show.
    void frame(bool on, bool drewFrame, float x, float y, float z);
}

#endif
