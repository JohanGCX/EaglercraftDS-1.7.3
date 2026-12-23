#ifndef RENDERER_H
#define RENDERER_H

#include <nds.h>

class Renderer {
public:
    void init();
    void setupProjection();  // renombrado: ya no configura la cámara, solo proyección
    static void setFogDistance(float rd);
    static float fogDistance();   // 1.2: the rd of the last setFogDistance   // 1.1: fog from 60 % to 85 % of rd (setupProjection uses the chunk mode's render distance)
};

#endif