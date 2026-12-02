#!/bin/bash
# Compile-check environment for an AI assistant working without devkitPro (Linux, no root needed).
# Ubuntu's arm-none-eabi GCC + libnds 2.0.2 / calico / libfat / libfilesystem headers + a few devkitPro newlib headers.
# It only COMPILES (no link, no .nds): check.sh = errors/warnings, size.sh = approximate RAM per object, gritsize.py = image data in RAM.
set -e
T=$HOME/tc; mkdir -p $T/debs $T/sysinc/sys $T/scripts; cd $T/debs
apt-get download gcc-arm-none-eabi binutils-arm-none-eabi libnewlib-arm-none-eabi libnewlib-dev libstdc++-arm-none-eabi-newlib libstdc++-arm-none-eabi-dev
for d in *.deb; do dpkg -x $d $T/root; done; cd $T; rm -rf debs
for r in libnds libfat libfilesystem calico; do git clone -q https://github.com/devkitPro/$r.git; done
(cd libnds && git checkout -q v2.0.2)
printf '#ifndef __LIBNDSVERSION_H__\n#define __LIBNDSVERSION_H__\n#define _LIBNDS_MAJOR_ 2\n#define _LIBNDS_MINOR_ 0\n#define _LIBNDS_PATCH_ 2\n#define _LIBNDS_STRING "libNDS Release 2.0.2"\n#endif\n' > libnds/include/nds/libversion.h
printf '#ifndef __LIBFATVERSION_H__\n#define __LIBFATVERSION_H__\n#define _LIBFAT_MAJOR_ 1\n#define _LIBFAT_MINOR_ 1\n#define _LIBFAT_PATCH_ 5\n#define _LIBFAT_STRING "libFAT Release 1.1.5"\n#endif\n' > libfat/include/libfatversion.h
N=https://raw.githubusercontent.com/devkitPro/newlib/devkitPro/newlib/libc
curl -sfL $N/include/sys/iosupport.h -o sysinc/sys/iosupport.h
curl -sfL $N/include/sys/statvfs.h -o sysinc/sys/statvfs.h
curl -sfL $N/sys/arm/sys/dirent.h -o sysinc/sys/dirent.h
curl -sfL $N/sys/arm/sys/lock.h -o sysinc/sys/lock.h
cp "$(dirname "$0")"/{check.sh,size.sh,gritstub.py,gritsize.py} $T/scripts/ && chmod +x $T/scripts/*.sh
echo "done: run \$HOME/tc/scripts/check.sh [file.cpp ...]"

# grit (to test graphics conversions, e.g. graphics/nitro -> nitrofiles/gfx): built from source against FreeImage from Ubuntu's .debs
mkdir -p $T/fi && cd $T/fi && apt-get download libfreeimage3 libfreeimage-dev libraw20 && for d in *.deb; do dpkg -x $d root; done
L=$T/fi/root/usr/lib/x86_64-linux-gnu
cd $T && git clone -q https://github.com/devkitPro/grit.git && cd grit && mkdir -p bld
g++ -O1 -w '-DPACKAGE_VERSION="0.9.2"' -I libgrit -I cldib -I extlib -I srcgrit -I $T/fi/root/usr/include \
  cldib/cldib_adjust.cpp cldib/cldib_conv.cpp cldib/cldib_core.cpp cldib/cldib_tmap.cpp cldib/cldib_tools.cpp cldib/cldib_wu.cpp \
  libgrit/cprs.cpp libgrit/cprs_huff.cpp libgrit/cprs_lz.cpp libgrit/cprs_rle.cpp libgrit/grit_core.cpp libgrit/grit_misc.cpp \
  libgrit/grit_prep.cpp libgrit/grit_shared.cpp libgrit/grit_xp.cpp libgrit/logger.cpp libgrit/pathfun.cpp \
  srcgrit/cli.cpp srcgrit/grit_main.cpp extlib/fi.cpp -L$L -lfreeimage -Wl,-rpath,$L -o bld/grit
printf '#!/bin/bash\nLD_LIBRARY_PATH=%s exec %s/grit/bld/grit "$@"\n' "$L" "$T" > $T/scripts/grit && chmod +x $T/scripts/grit
echo "grit: \$HOME/tc/scripts/grit"
