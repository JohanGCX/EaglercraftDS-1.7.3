#!/bin/bash
# build.sh <objdir>: links the bench with the project objects in <objdir> (default: $HOME/tc/build/obj)
T=${TC:-$HOME/tc}; R=$T/root/usr; B=$T/build; O=${1:-$B/obj}
PROJECT=${PROJECT:-$(cd "$(dirname "$0")/../.." && pwd)}
cd "$(dirname "$0")"; mkdir -p work
CXX=$R/bin/arm-none-eabi-g++
FLAGS="-D__NDS__ -g -Wall -O2 -march=armv5te -mtune=arm946e-s -fomit-frame-pointer -ffast-math -ffunction-sections -fdata-sections -mthumb -mthumb-interwork -DARM9 -fno-rtti -fno-exceptions -fno-threadsafe-statics -std=gnu++11 -nostdinc -nostdinc++"
INC="-isystem $R/include/newlib/c++/10.3.1 -isystem $R/include/newlib/c++/10.3.1/arm-none-eabi/thumb/v5te -isystem $R/include/newlib/c++/10.3.1/arm-none-eabi -isystem $R/lib/gcc/arm-none-eabi/10.3.1/include -isystem $R/lib/gcc/arm-none-eabi/10.3.1/include-fixed -isystem $T/sysinc -isystem $R/include/newlib -I$T/libnds/include -I$T/calico/include -I$T/libfat/include -I$T/libfilesystem/include -I$B/gen -I$PROJECT/source"
$CXX $FLAGS $INC -c bench.cpp -o work/bench.o || exit 1
OBJS=$(ls $O/*.o | grep -v "/main.o")
$R/bin/arm-none-eabi-as -march=armv5te -mthumb-interwork work/stubs.s -o work/stubs.o && $CXX -nostartfiles -nostdlib -T link.ld -Wl,--gc-sections -o ${2:-work/bench.elf} work/bench.o work/stubs.o $OBJS \
  -L$R/lib/gcc/arm-none-eabi/10.3.1 -L$R/lib/arm-none-eabi/newlib -Wl,--start-group -lm -lc -lgcc -Wl,--end-group 2> work/link.log
$R/bin/arm-none-eabi-nm -n -C ${2:-work/bench.elf} > work/bench.sym
$R/bin/arm-none-eabi-size ${2:-work/bench.elf}
