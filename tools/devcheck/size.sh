#!/bin/bash
# Approximate ARM9 RAM use: code+data+bss of every project object (before --gc-sections, so a bit high) + grit data estimate.
T=$HOME/tc; S=$T/root/usr/bin/arm-none-eabi-size
$S -t $T/build/obj/*.o | awk 'NR>1 && $6!="(TOTALS)"{print $4, $6}' | sort -rn | head -${1:-15} | awk '{printf "%6d KB %s\n", $1/1024, $2}' | sed "s#$T/build/obj/##"
$S -t $T/build/obj/*.o | tail -1 | awk '{printf "objects: text %d KB  data %d KB  bss %d KB  total %d KB\n", $1/1024, $2/1024, $3/1024, $4/1024}'
