#!/bin/bash
# lists the undefined symbols of the bench link and writes stubs.s (functions return 0, known data symbols are zero words)
T=${TC:-$HOME/tc}; R=$T/root/usr; O=${1:-$T/build/obj}
cd "$(dirname "$0")"; mkdir -p work
OBJS=$(ls $O/*.o | grep -v "/main.o")
$R/bin/arm-none-eabi-g++ -nostartfiles -nostdlib -T link.ld -Wl,--gc-sections -o /dev/null work/bench.o $OBJS \
  -L$R/lib/gcc/arm-none-eabi/10.3.1 -L$R/lib/arm-none-eabi/newlib -Wl,--start-group -lm -lc -lgcc -Wl,--end-group 2>&1 | grep -o "undefined reference to \`[^']*'" | sed "s/undefined reference to \`//; s/'$//" | sort -u > work/undef.txt
# demangled names -> mangled: take them from the objects' symbol tables
for o in work/bench.o $OBJS; do $R/bin/arm-none-eabi-nm $o | awk '$1=="U"{print $2}'; done | sort -u > work/undef_mangled_all.txt
{
echo ".syntax unified"; echo ".thumb"
while read m; do
  d=$(echo "$m" | $R/bin/arm-none-eabi-c++filt)
  grep -qxF "$d" work/undef.txt || grep -qxF "$m" work/undef.txt || continue
  case "$m" in
    cpuGetTiming) echo ".text"; echo ".weak $m"; echo ".thumb_func"; echo ".balign 2"; echo "$m: ldr r0, =0x04FFF000"; echo "  ldr r0, [r0]"; echo "  bx lr"; echo ".ltorg" ;;
    _open) echo ".text"; echo ".weak $m"; echo ".thumb_func"; echo ".balign 2"; echo "$m: movs r0, #0"; echo "  subs r0, r0, #1"; echo "  bx lr" ;;
    _write) echo ".text"; echo ".weak $m"; echo ".thumb_func"; echo ".balign 2"; echo "$m: movs r0, r2"; echo "  bx lr" ;;
    g_isTwlMode|_ZSt7nothrow|__dsimode*) echo ".data"; echo ".weak $m"; echo ".balign 4"; echo "$m: .word 0"; echo ".text" ;;
    *) echo ".text"; echo ".weak $m"; echo ".thumb_func"; echo ".balign 2"; echo "$m: movs r0, #0"; echo "  bx lr" ;;
  esac
done < <( { cat work/undef_mangled_all.txt; grep -v "[(: ]" work/undef.txt; } | sort -u )
} > work/stubs.s
wc -l work/undef.txt
