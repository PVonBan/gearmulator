#!/bin/bash
# usage: matrix.sh <exe> <out>
EXE=$1; OUT=$2; ROM=/home/claude/work/rom
: > $OUT
for r in 44100 48000 96000 192000; do
  for m in $(seq 0 24); do $EXE $ROM $r 4 m$m >> $OUT; done
  for mode in 0 1 2 3 4; do
    for mask in 0 31 21 10; do
      for ib in "34:100" "100:100" "100:0" "0:50"; do
        $EXE $ROM $r 3 k$mode:$mask:$ib >> $OUT
      done
    done
  done
done
