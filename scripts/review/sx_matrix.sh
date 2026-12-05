#!/bin/bash
R=/home/claude/work/ds-clang/source/ronaldo/sxx330/sxxTestConsole/sxxRender
fail=0; n=0
h() { sed -n 's/.*hash=\([0-9a-f]*\).*/\1/p'; }
chk() { # rom envs secs scene
  a=$(env $2 $R "$1" 44100 $3 $4 2>&1); b=$(env $2 $R "$1" 44100 $3 $4 2>&1); n=$((n+1))
  nf=$(echo "$a"|sed -n 's/.*nonfinite=\([0-9]*\).*/\1/p'); pk=$(echo "$a"|sed -n 's/.*peak=\([0-9.]*\).*/\1/p')
  ok=1; [ -z "$(echo "$a"|h)" ] && ok=0; [ "$(echo "$a"|h)" != "$(echo "$b"|h)" ] && ok=0; [ "$nf" != 0 ] && ok=0
  awk -v p="$pk" 'BEGIN{exit !(p>4)}' && ok=0
  [ $ok = 0 ] && { fail=$((fail+1)); echo "FAIL [$2] $1 $4 :: $a"; }
}
for v in r d x; do
  ROM=$(ls /home/claude/work/rom_$v/*)
  for m in $(seq 0 127); do
    a=$(SX_BLOCK=64 $R "$ROM" 44100 2 p$m|h); b=$(SX_BLOCK=777 $R "$ROM" 44100 2 p$m|h); n=$((n+1))
    [ "$a" != "$b" ] && { fail=$((fail+1)); echo "BLOCKVAR $v p$m $a $b"; }
    chk "$ROM" "SX_BLOCK=256" 2 p$m
  done
  for scene in p0 p5 p20 p40 p77 p99 p127; do
    chk "$ROM" "SX_SWEEP=1" 5 $scene; chk "$ROM" "SX_SWEEP=1 SX_BLOCK=32" 4 $scene
    chk "$ROM" "SX_TRANSPORT=1.1" 5 $scene; chk "$ROM" "SX_TRANSPORT=0.9 SX_BLOCK=512" 4 $scene
    chk "$ROM" "SX_SWEEP=1 SX_TRANSPORT=1.3" 5 $scene
    chk "$ROM" "SX_SILENT=1 SX_BLOCK=256" 12 $scene
  done
done
echo "SX MATRIX runs=$n failures=$fail"
