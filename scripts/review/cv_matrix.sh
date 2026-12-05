#!/bin/bash
R=/home/claude/work/ds-clang/source/ronaldo/candyverb/candyVerbTestConsole/candyVerbRender
ROM="/home/claude/work/rom_cv/Roland - DEP-5 - ROM-A - V1.6.BIN"
fail=0; n=0
h() { sed -n 's/.*hash=\([0-9a-f]*\).*/\1/p'; }
chk() { # envs rate secs scene
  a=$(env $1 $R "$ROM" $2 $3 $4 2>&1); b=$(env $1 $R "$ROM" $2 $3 $4 2>&1); n=$((n+1))
  nf=$(echo "$a"|sed -n 's/.*nonfinite=\([0-9]*\).*/\1/p'); pk=$(echo "$a"|sed -n 's/.*peak=\([0-9.]*\).*/\1/p')
  ok=1; [ -z "$(echo "$a"|h)" ] && ok=0; [ "$(echo "$a"|h)" != "$(echo "$b"|h)" ] && ok=0; [ "$nf" != 0 ] && ok=0
  awk -v p="$pk" 'BEGIN{exit !(p>4)}' && ok=0
  [ $ok = 0 ] && { fail=$((fail+1)); echo "FAIL [$1] $2 $4 :: $a"; }
}
for m in $(seq 0 98); do
  a=$(CV_BLOCK=64 $R "$ROM" 48000 3 m$m|h); b=$(CV_BLOCK=777 $R "$ROM" 48000 3 m$m|h); n=$((n+1))
  [ "$a" != "$b" ] && { fail=$((fail+1)); echo "BLOCKVAR m$m $a $b"; }
  chk "CV_BLOCK=256" 48000 3 m$m
done
for rate in 44100 96000 192000; do for m in 0 7 13 25 40 77; do
  a=$(CV_BLOCK=32 $R "$ROM" $rate 3 m$m|h); b=$(CV_BLOCK=1024 $R "$ROM" $rate 3 m$m|h); n=$((n+1))
  [ "$a" != "$b" ] && { fail=$((fail+1)); echo "BLOCKVAR $rate m$m"; }
done; done
for al in $(seq 0 10); do for t in 0 11 21; do chk "CV_BLOCK=256" 48000 3 a$al:$t:34:70; done; done
for scene in m0 m4 m9 m13 m19 m40 a0:0:34:100 a6:5:60:50 a9:0:34:100; do
  for sw in 48000:96000 96000:44100 44100:192000 192000:48000 48000:48000; do chk "CV_RATE=1.5:${sw##*:}" ${sw%%:*} 4 $scene; done
  chk "CV_SWEEP=1" 48000 5 $scene; chk "CV_SWEEP=1 CV_BLOCK=64" 44100 4 $scene
  chk "CV_TRANSPORT=1.1" 48000 5 $scene; chk "CV_TRANSPORT=0.9 CV_BLOCK=512" 96000 4 $scene
  chk "CV_SWEEP=1 CV_TRANSPORT=1.3 CV_RATE=2:96000" 48000 5 $scene
  chk "CV_SILENT=1 CV_BLOCK=256" 48000 12 $scene
done
echo "CV MATRIX runs=$n failures=$fail"
