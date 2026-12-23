#ifndef NAMETAG_H
#define NAMETAG_H

// 1.2: the name above the other player in local multiplayer (RenderLiving.renderLivingLabel): white text on a dark translucent box,
// always facing the camera, unlit. The letters come from the sign font atlas (Texture::signFontTextureID), so no new VRAM.
namespace NameTag {
    // (x, y, z) = the middle of the bottom of the label in world coordinates; camYaw / camPitch = the camera (Player yaw, pitch)
    void draw(const char* name, float x, float y, float z, float camYaw, float camPitch, bool sneaking);
}

#endif
