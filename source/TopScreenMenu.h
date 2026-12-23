#ifndef TOPSCREENMENU_H
#define TOPSCREENMENU_H

class TopScreenMenu {
public:
    static void init();    // muestra el bitmap de menú en la pantalla superior (el logo estático de siempre)
    static void initFromSplash();   // 1.1: at boot, straight from the Mojang logo to the panorama (no dark background in between)
    static void tick();    // un cuadro del menú principal: el panorama giratorio con el logo encima (arranca solo la primera vez)
    static void suspend(); // al salir del menú principal: libera el panorama y vuelve al logo estático. No hace nada si no estaba activo
    // 1.2: Skins menu: the title image without the logo (mclogomenu_nologo) and the player in 3D over the panorama, with the skin in use
    static void setPlayerShown(bool on);
};

#endif