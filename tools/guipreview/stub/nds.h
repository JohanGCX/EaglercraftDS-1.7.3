#pragma once
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int16_t s16; typedef int32_t s32;
enum { KEY_A=1, KEY_B=2, KEY_SELECT=4, KEY_START=8, KEY_RIGHT=16, KEY_LEFT=32, KEY_UP=64, KEY_DOWN=128, KEY_R=256, KEY_L=512, KEY_X=1024, KEY_Y=2048, KEY_TOUCH=4096 };
struct touchPosition { u16 rawx, rawy, px, py; };
extern touchPosition g_touch;
inline void touchRead(touchPosition* t) { *t = g_touch; }
inline bool isDSiMode() { return true; }
