// Emulator edition only (MC_EMULATOR): with no SD card the default device is NitroFS, which is read-only and has no mkdir, rmdir,
// remove or rename (its devoptab entries are NULL). Calling one of them jumped to address 0 and froze the game at boot
// (WorldSave::ensureDirectoryStructure). The Makefile links with -Wl,--wrap for these four functions, so every call in the game
// lands here instead and simply fails, as it would on a card with no free space.
#ifdef MC_EMULATOR
#include <errno.h>
#include <sys/types.h>

extern "C" {
int __wrap_mkdir(const char* path, mode_t mode) { (void)path; (void)mode; errno = ENOSYS; return -1; }
int __wrap_rmdir(const char* path) { (void)path; errno = ENOSYS; return -1; }
int __wrap_remove(const char* path) { (void)path; errno = ENOSYS; return -1; }
int __wrap_rename(const char* from, const char* to) { (void)from; (void)to; errno = ENOSYS; return -1; }
}
#endif
