#!/bin/bash
# usage: je_matrix.sh <jeRender> <rom> <home>   JE-8086: block (at the device's own 88.2 kHz, bit-identical), interpreter against
# JIT, latency, host rates, rate switches, transport, dense controllers, release tails. Two jobs at a time.
export R=$1 ROM=$2 H=$3
one() { echo "$5|$(env ${1//,/ } $R "$ROM" "$H" $2 $3 $4 2>&1 | grep -E '^scene|^error')"; }
export -f one
{
for s in f0 f9 f23 f41 f63 p5 p64 p120; do
  for b in 256 37 64 1024; do echo "JE_BLOCK=$b 88200 3 $s same:$s"; done
  echo "JE_ENGINE=interpreter 88200 3 $s same:$s"
done
for s in f0 p0 p64; do for m in JE_X=1 JE_SYNC=1 JE_ENGINE=interpreter; do echo "JE_BLOCK=256,$m,JE_PROGRAMS=0.7 48000 6 $s presets:$s"; done; done
for r in 44100 48000 96000 192000; do for b in 37 512; do echo "JE_BLOCK=$b $r 3 f0 rate$r/$b"; echo "JE_BLOCK=$b $r 3 f0 rate$r/$b"; done; done
for sw in 1.5:96000 1.5:44100 1.5:192000; do for k in 1 2; do echo "JE_RATE=$sw 48000 4 f9 switch$sw"; done; done
for t in 0.7 1.1; do for k in 1 2; do echo "JE_TRANSPORT=$t 48000 5 f9 transport$t"; done; done
for k in 1 2; do echo "JE_BEND=1 48000 4 f9 bend"; done
for l in 1 2 4; do for k in 1 2; do echo "JE_LATENCY=$l 48000 4 f0 latency$l"; done; done
for s in f0 f9 f23 f41 p5 p64; do echo "JE_RELEASE=2 48000 12 $s release-$s"; done
} | xargs -P 2 -L 1 bash -c 'one "$@"' _ > matrix.txt
python3 - <<'P'
import re,collections
g=collections.defaultdict(list); bad=0
for l in open('matrix.txt'):
    k,v=l.rstrip().split('|',1); g[k].append(v)
for k,v in sorted(g.items()):
    h={re.search(r'hash=(\w+)',x).group(1) if 'hash=' in x else 'none' for x in v}
    f=[x for x in v if 'nonfinite=0 ' not in x or 'peak=0.0000' in x]
    r=k.startswith('release') and float(re.search(r'tail=([\d.]+)',v[0]).group(1))>2e-3
    if len(h)>1 or f or r: bad+=1; print('FAIL',k,v[:3])
print('JE MATRIX runs',sum(map(len,g.values())),'groups',len(g),'failures',bad)
P
