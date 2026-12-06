#!/bin/bash
# Looks at a plug-in's editor without a desktop: opens it in pluginTester (-editor -window) on a headless X server with
# a window manager, captures the screen, then does each step and captures again. Linux, needs xvfb-run, openbox,
# xdotool and ImageMagick's import; the product's ROM in ~/.local/share/The Usual Suspects/<product>/roms and
# disclaimerSeen=1 in its config.
#   scripts/editor_snapshot.sh <tester> <plugin.vst3> <out-prefix> [step ...]
#   step: x,y (left click)  r:x,y (right click)  key:<xdotool key>, e.g. key:ctrl+2
# Writes <out-prefix>_0.png (as opened) and <out-prefix>_<n>.png after step n.
[ -n "$INNER" ] || exec env INNER=1 xvfb-run -a -s "-screen 0 2400x1500x24" "$0" "$@"
T=$1; PLUGIN=$2; OUT=$3; shift 3
openbox >/dev/null 2>&1 &
sleep 1
"$T" -plugin "$PLUGIN" -editor -window -forever > "$OUT.log" 2>&1 &
P=$!
sleep 30
xdotool mousemove 500 100; sleep 1
import -window root "${OUT}_0.png"
n=1
for c in "$@"; do
	if [[ "$c" == key:* ]]; then xdotool key "${c#key:}"
	elif [[ "$c" == r:* ]]; then c=${c#r:}; xdotool mousemove "${c%,*}" "${c#*,}" click 3
	else xdotool mousemove "${c%,*}" "${c#*,}" click 1; fi
	sleep 3
	import -window root "${OUT}_$n.png"
	n=$((n + 1))
done
kill $P 2>/dev/null; sleep 1; kill -9 $P 2>/dev/null
