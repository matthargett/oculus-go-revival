#!/bin/bash
# fn.sh <all.s> <startaddr-hex> <endaddr-hex>  : print disassembly lines in [start,end)
awk -v s=$((16#$2)) -v e=$((16#$3)) 'match($1,/^[0-9a-f]+:$/){a=strtonum("0x" substr($1,1,length($1)-1)); if(a>=s && a<e) print}' "$1"
