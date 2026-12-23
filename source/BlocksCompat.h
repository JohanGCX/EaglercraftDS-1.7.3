#ifndef BLOCKSCOMPAT_H
#define BLOCKSCOMPAT_H

// 1.2: force-included by the BlocksDS Makefile (-include) in every source file. It maps the few devkitPro-only names the code uses,
// so the same sources still build with devkitPro while the migration is tested.
//  - iprintf: newlib's integer-only printf. picolibc has no iprintf; the Makefile selects its integer-only printf project-wide
//    (PICOLIBC_INTEGER_PRINTF_SCANF), which is the same thing.
//  - pmMainLoop: power management of devkitPro's libnds 2 (Calico). BlocksDS handles the lid and the power button in its ARM7 core.
#ifdef __BLOCKSDS__
#define iprintf printf
#define pmMainLoop() true
#endif

#endif
