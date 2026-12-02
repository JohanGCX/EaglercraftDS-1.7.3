#ifndef TEXTURE_H
#define TEXTURE_H

#include <nds/ndstypes.h>

// Los cuadros: la textura va reducida a 128 x 128 (16 KB). Si la VRAM no alcanza, activar la linea de abajo: 64 x 64 (4 KB, mas borrosa).
// #define PAINTING_TEX_64
#ifdef PAINTING_TEX_64
#define PAINTING_UV 4   // texeles x 16 por pixel de kz.png
#else
#define PAINTING_UV 8
#endif

class Texture {
public:
    static bool loadTerrainAtlas();
    static bool loadSkinAtlas();
    static bool loadItemsAtlas();
    static bool loadIconsAtlas();
    static bool loadCartAtlas();    // cart.png: la vagoneta, 64 x 32
    static bool loadBoatAtlas();    // boat.png: el bote, 64 x 32
    static void unloadEntityTextures();   // libera la VRAM de las entidades mientras el menu muestra el panorama
    static void reloadEntityTextures();   // las vuelve a cargar (no hace nada si ya estan)
    static void refreshEntityTextures();  // un texture pack cambio sus bitmaps: si estan en la VRAM, se suben otra vez (si no, ya se cargan de los nuevos)
    static bool loadAnimalAtlases(); // cow.png, pig.png y chicken.png: 64 x 32 cada una
    static bool loadHostileAtlases(); // zombie, skeleton, spider, spidereyes, creeper, pigzombie, ghast, ghastfire, slime, squid, wolf, wolfangry y wolftame: 64 x 32 cada una, con transparencia
    static bool loadPaintingAtlas();   // kz.png reducido (PaintingTex.h), 256 colores
    static bool loadSheepAtlas();   // sheep.png: piel arriba y lana abajo, 64 x 64   // icons.png (mira, corazones, armadura, burbujas), recortado a 128 x 32

    static int textureID;
    static int skinTextureID;
    static int itemsTextureID;
    static int iconsTextureID;
    static int sheepTextureID;
    static int cartTextureID;
    static int boatTextureID;
    static int cowTextureID;
    static int pigTextureID;
    static int chickenTextureID;
    static int saddleTextureID;   // 1.1: mob/saddle.png (RenderPig's saddle pass); 0 = no VRAM: the saddle is drawn in flat colours
    static int zombieTextureID;
    static int skeletonTextureID;
    static int spiderTextureID;
    static int spidereyesTextureID;
    static int creeperTextureID;
    static int pigzombieTextureID;
    static int ghastTextureID;
    static int ghastfireTextureID;
    static int slimeTextureID;
    static int squidTextureID;
    static int wolfTextureID;
    static int wolfangryTextureID;
    static int wolftameTextureID;
    static int skySunTextureID;    // sol y luna de la Beta (32 x 32, 16 colores)
    static int skyMoonTextureID;
    static bool loadSkyTextures();
    static void vramStats(int& freeKB, int& largestKB);
    // 1.1: armor textures (armor/cloth|iron|diamond|gold_1|2.png of the Beta, 64 x 32, 256 colours, index 0 transparent) from NitroFS
    // (graphics/nitro/armor_*). [material: 0 leather, 1 iron, 2 diamond, 3 gold][layer: 0 = _1 (helmet, chest, boots), 1 = _2 (leggings)].
    // 0 = not loaded (no VRAM or no file): SteveModel then draws the old flat-colour armor.
    static int armorTextureID[4][2];
    static bool loadArmorTextures();   // uploads armorBitmap/armorPal to the VRAM (missing pieces keep id 0)
    // The armor texels live in RAM (20 KB) so texture packs can replace them like every other entity texture (TexturePack SLOTS).
    // initArmorData fills them from NitroFS once at boot, before TexturePack::boot; armorReady says which ones were read.
    static u8 armorBitmap[4][2][64 * 32];
    static u16 armorPal[4][2][256];
    static bool armorReady[4][2];
    static void initArmorData();   // debug screen: free texture VRAM (banks mapped as texture) and the largest free block
    static int paintingTextureID;
    static int signTextureID;      // sign.png: tablero y poste del cartel
    static int signFontTextureID;  // atlas de letras (4 x 6) armado al arrancar desde MenuFont
};

#endif