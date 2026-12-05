#!/bin/bash
R=/home/claude/work/ds-clang/source/ronaldo/ol3s/ol3sTestConsole/ol3sRender
ROM="/home/claude/work/rom_ol/Boss SE-70 v1.01 (27C4001).BIN"
fail=0; n=0
h() { sed -n 's/.*hash=\([0-9a-f]*\).*/\1/p'; }
chk() { # envs rate secs scene
  a=$(env $1 $R "$ROM" $2 $3 $4 2>&1); b=$(env $1 $R "$ROM" $2 $3 $4 2>&1); n=$((n+1))
  nf=$(echo "$a"|sed -n 's/.*nonfinite=\([0-9]*\).*/\1/p'); pk=$(echo "$a"|sed -n 's/.*peak=\([0-9.]*\).*/\1/p')
  ok=1; [ -z "$(echo "$a"|h)" ] && ok=0; [ "$(echo "$a"|h)" != "$(echo "$b"|h)" ] && ok=0; [ "$nf" != 0 ] && ok=0
  awk -v p="$pk" 'BEGIN{exit !(p>4)}' && ok=0
  [ $ok = 0 ] && { fail=$((fail+1)); echo "FAIL [$1] $2 $4 :: $a"; }
}
for m in $(seq 0 99); do
  a=$(OL_BLOCK=64 $R "$ROM" 48000 2 p$m|h); b=$(OL_BLOCK=777 $R "$ROM" 48000 2 p$m|h); n=$((n+1))
  [ "$a" != "$b" ] && { fail=$((fail+1)); echo "BLOCKVAR p$m $a $b"; }
  chk "OL_BLOCK=256" 48000 2 p$m
done
for rate in 44100 96000 192000; do for m in 0 7 13 25 40 77; do
  a=$(OL_BLOCK=32 $R "$ROM" $rate 2 p$m|h); b=$(OL_BLOCK=1024 $R "$ROM" $rate 2 p$m|h); n=$((n+1))
  [ "$a" != "$b" ] && { fail=$((fail+1)); echo "BLOCKVAR $rate p$m"; }
done; done
for scene in p0 p4 p9 p13 p19 p40 p64 p99; do
  for sw in 48000:96000 96000:44100 44100:192000 192000:48000 48000:48000; do chk "OL_RATE=1.5:${sw##*:}" ${sw%%:*} 4 $scene; done
  chk "OL_SWEEP=1" 48000 5 $scene; chk "OL_SWEEP=1 OL_BLOCK=64" 44100 4 $scene
  chk "OL_TRANSPORT=1.1" 48000 5 $scene; chk "OL_TRANSPORT=0.9 OL_BLOCK=512" 96000 4 $scene
  chk "OL_SWEEP=1 OL_TRANSPORT=1.3 OL_RATE=2:96000" 48000 5 $scene
  chk "OL_SILENT=1 OL_BLOCK=256" 48000 12 $scene
done
echo "OL MATRIX runs=$n failures=$fail"
