#!/bin/bash
# Compile-check every source/*.cpp of the project with the project's flags (no link).
# usage: check.sh [file.cpp ...]
T=$HOME/tc; R=$T/root/usr; P=${PROJECT:-$HOME/mnt/EaglercraftDS-1.7.3}; B=$T/build
rm -rf $B/gen; mkdir -p $B/gen $B/obj
python3 $T/scripts/gritstub.py $P/graphics $B/gen
CXX=$R/bin/arm-none-eabi-g++
FLAGS="-D__NDS__ -g -Wall -O2 -march=armv5te -mtune=arm946e-s -fomit-frame-pointer -ffast-math -ffunction-sections -fdata-sections -mthumb -mthumb-interwork -DARM9 -fno-rtti -fno-exceptions -fno-threadsafe-statics -std=gnu++11 -nostdinc -nostdinc++"
INC="-isystem $R/include/newlib/c++/10.3.1 -isystem $R/include/newlib/c++/10.3.1/arm-none-eabi/thumb/v5te -isystem $R/include/newlib/c++/10.3.1/arm-none-eabi -isystem $R/lib/gcc/arm-none-eabi/10.3.1/include -isystem $R/lib/gcc/arm-none-eabi/10.3.1/include-fixed -isystem $T/sysinc -isystem $R/include/newlib -I$T/libnds/include -I$T/calico/include -I$T/libfat/include -I$T/libfilesystem/include -I$B/gen"
files="$@"; [ -z "$files" ] && files=$(cd $P/source && ls *.cpp)
fail=0
for f in $files; do
  if ! $CXX $FLAGS $INC -c $P/source/$f -o $B/obj/${f%.cpp}.o 2> $B/obj/${f%.cpp}.log; then echo "FAIL $f"; fail=1; fi
done
[ $fail = 0 ] && echo ALL_OK
