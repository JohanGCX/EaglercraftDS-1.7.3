#ifndef STEVEMODEL_H
#define STEVEMODEL_H

#include <nds.h>
#include "BlockType.h"

// Modelo del jugador en tercera persona (ModelBiped + RenderPlayer de Beta 1.7.3) con la textura char.png.
// Solo hay vista trasera, asi que no se envia la cara frontal de cada pieza (nunca se ve): 30 poligonos en vez de 36.
namespace SteveModel {
    static const signed char PUMPKIN_HEAD = 4;   // 1.1: armor[0] value for a pumpkin worn on the head (RenderPlayer.renderSpecials)
    void init();                      // arma la geometria, una vez
    void reset(float yaw);            // al entrar a un mundo o reaparecer
    // 1.2: which player the next reset / tick / draw is for (0 = this console's player, 1 = the other one in local multiplayer); back to 0 after
    void useSlot(int slot);

    // Un tick de 20 Hz (EntityLiving.onUpdate): giro del cuerpo, balanceo de piernas y brazos
    void tick(float yaw, float movedX, float movedZ, float swingProgressNow, bool sneak);

    // Dibuja al jugador con la matriz de la camara ya puesta. feetX/feetY/feetZ: los pies; yaw y pitch del jugador (grados, como Player).
    void draw(float feetX, float feetY, float feetZ, float yaw, float pitch, float partialTick, float swingProgress,
              unsigned char lightLevel, bool hurt, int deathTime, bool sneak, BlockType held, bool riding = false,   // riding: sentado en una vagoneta o un bote
              int sleepDir = -1,   // sleepDir: 0 a 3 = acostado en una cama con esa direccion (feetY = los ojos - 0,2); -1 = no duerme
              const signed char* armor = nullptr);   // armadura puesta: material de casco, peto, pantalones y botas (0 cuero, 1 hierro, 2 diamante, 3 oro; -1 = nada)

    // 1.2: the player shown in a menu (inventory top screen, skins menu), MCPE 0.6.1 style: facing the viewer, swaying and walking on the spot.
    // centerX / feetY in screen pixels (y from the top), pxPerBlock = size, timeS = seconds (drives the animation). Uses its own projection.
    void drawGui(float centerX, float feetY, float pxPerBlock, float timeS, BlockType held, const signed char* armor);
}

#endif
