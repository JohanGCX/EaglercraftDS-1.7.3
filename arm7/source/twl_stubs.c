// SPDX-License-Identifier: Zlib
//
// 1.2: DSWiFi's DSi-mode driver left out of the ARM7 core.
//
// The game only uses the DS-mode Wi-Fi (local multiplayer, Wifi_InitDefault without WIFI_ATTEMPT_DSI_MODE), which also runs on a DSi.
// DSWiFi's setup.c calls its DSi-mode driver (Atheros SDIO, WPA) only when the ARM9 asks for DSi mode. These empty definitions satisfy
// those calls, so the linker does not pull the driver's objects out of libdswifi7.a. That driver is the 25 KB "ARM7i" part of the stock
// arm7_dswifi.elf; with it, TWiLight Menu++ hung on white screens in DSi mode (also with tools/nifitest). Without it the ARM7i part is the
// size of the other cores (~8 KB), which boot fine in DSi mode.
//
// If the link ever fails with "multiple definition of Wifi_TWL_...", a newer DSWiFi needs another symbol from those objects: build with
// `make ARM7_STOCK=1` (the stock core) and update this file.

void Wifi_TWL_Init(void) {}
void Wifi_TWL_Deinit(void) {}
void Wifi_TWL_Start(void) {}
void Wifi_TWL_Stop(void) {}
void Wifi_TWL_Update(void) {}
void Wifi_TWL_SetupFilterMode(int mode) { (void)mode; }
