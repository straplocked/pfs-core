#!/usr/bin/env bash
# Captures the picture of a plugin with bigger text and its View menu open.
#
# Usage: capture_text_size.sh <doc-shot-host> <scene> <out.png> <width> <height> <view-x> <view-y> [scale]
#   width, height: the window at 100 %; view-x, view-y: its View button, also at 100 %
# Needs: Xvfb, xdotool and ImageMagick.
set -euo pipefail
host="$1" scene="$2" out="$3" w="$4" h="$5" x="$6" y="$7" scale="${8:-150}"
work="$(mktemp -d)"
export DISPLAY=:$((200 + RANDOM % 700)) HOME="$work" XDG_CONFIG_HOME="$work/.config" DOC_SHOT_SECONDS=60
mkdir -p "$XDG_CONFIG_HOME/Advanced Plugins"
printf %s "$scale" > "$XDG_CONFIG_HOME/Advanced Plugins/scale.txt"

# The window leaves 20 x 80 px of the screen for the frame of the host
W=$((w * scale / 100)) H=$((h * scale / 100))
Xvfb "$DISPLAY" -screen 0 $((W + 20))x$((H + 80))x24 -nolisten tcp >/dev/null 2>&1 &
xvfb_pid=$! host_pid=
trap 'kill $host_pid $xvfb_pid 2>/dev/null || true; rm -rf "$work"' EXIT
sleep 1
"$host" "$scene" >/dev/null 2>&1 &
host_pid=$!
xdotool mousemove $((W + 10)) $((H + 60))
sleep 6
xdotool mousemove $((x * scale / 100)) $((y * scale / 100)) click 1
sleep 1
import -window root -crop "${W}x${H}+0+0" +repage "$out"
echo "$out"
