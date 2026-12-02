#include "BlockType.h"

// 1.1: the flag table of the most used type predicates (see blockTypeFlags in BlockType.h), built once from the *Raw definitions
unsigned char g_blockTypeFlags[256];
bool g_blockTypeFlagsReady = false;

void initBlockTypeFlags() {
    for (int i = 0; i < 256; i++) {
        const BlockType t = (BlockType)i;
        g_blockTypeFlags[i] = (unsigned char)((isPartialBlockRaw(t) ? BTF_PARTIAL : 0) | (isTorchBlockRaw(t) ? BTF_TORCH : 0) |
                                              (isCrossPlantRaw(t) ? BTF_CROSS : 0) | (isLightOpaqueRaw(t) ? BTF_LIGHT_OPAQUE : 0) |
                                              (lightDimRaw(t) == 3 ? BTF_LIGHT_DIM : 0));
    }
    g_blockTypeFlagsReady = true;
}
