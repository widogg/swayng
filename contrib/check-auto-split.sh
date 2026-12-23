#!/bin/bash
# Headless check of auto_split and of moving a window that is alone in a split.
# Needs python3 with GTK 3 and jq. Usage: contrib/check-auto-split.sh [build-dir]
set -eu
BUILD=$(realpath "${1:-build}")
TMP=$(mktemp -d)
trap 'kill $PID 2>/dev/null; rm -rf "$TMP"' EXIT

cat >"$TMP/config" <<'EOC'
output HEADLESS-1 resolution 1000x600
default_border none
animation_duration_ms 0
focus_follows_mouse no
for_window [title="dialog"] floating enable
EOC

cat >"$TMP/window.py" <<'EOC'
import sys
import gi
gi.require_version("Gtk", "3.0")
from gi.repository import Gtk
window = Gtk.Window(title=sys.argv[1])
window.set_decorated(False)
window.connect("destroy", Gtk.main_quit)
window.show_all()
Gtk.main()
EOC

env -u WAYLAND_DISPLAY -u SWAYSOCK -u SWAYNGSOCK WLR_BACKENDS=headless \
	WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=gles2 \
	"$BUILD/sway/swayng" -c "$TMP/config" >"$TMP/log" 2>&1 &
PID=$!
SOCK=/run/user/$UID/swayng-ipc.$UID.$PID.sock
for _ in $(seq 100); do [ -S "$SOCK" ] && break; sleep 0.1; done
msg() { SWAYNGSOCK=$SOCK timeout 5 "$BUILD/swaymsg/swayngmsg" "$@"; }
run() { msg "$1" >/dev/null || true; sleep 0.2; }
rects() {
	msg -t get_tree | jq -c '[..|objects|select(.type? == "con" and .pid?)
		|select(.visible)|[.name, .rect.x, .rect.y, .rect.width, .rect.height]]
		|sort|map(join(" "))|join(", ")' | tr -d '"'
}
open_window() {
	# exec inherits the compositor's WAYLAND_DISPLAY, never the live session's
	run "exec env GDK_BACKEND=wayland python3 $TMP/window.py $1"
	for _ in $(seq 50); do
		msg -t get_tree | grep -q "\"name\": \"$1\"" && break
		sleep 0.1
	done
	sleep 0.2
}

FAIL=0
# expect <what> <"name x y width height" of each tiled window>
expect() {
	local got
	got=$(rects) || got="no answer from swayng"
	if [ "$got" != "$2" ]; then
		echo "FAIL: $1: got '$got', want '$2'"
		FAIL=1
	fi
}

open_window a
open_window b
open_window c
expect "off by default" "a 0 0 333 600, b 333 0 333 600, c 666 0 334 600"

run "workspace 2"
run "auto_split on"
run "auto_split_keep 70"
open_window a
expect "the first window gets it all" "a 0 0 1000 600"
open_window b
expect "the old window keeps its share" "a 0 0 700 600, b 700 0 300 600"
open_window c
expect "splits alternate" "a 0 0 700 600, b 700 0 300 420, c 700 420 300 180"
open_window dialog
expect "a floating window splits nothing" \
	"a 0 0 700 600, b 700 0 300 420, c 700 420 300 180"
run '[title="dialog"] kill'
run '[title="a" workspace=2] focus'
open_window dialog
expect "a floating window shrinks nothing" \
	"a 0 0 700 600, b 700 0 300 420, c 700 420 300 180"
run '[title="dialog"] kill'
run '[title="a" workspace=2] focus'
open_window d
expect "a split takes no space from the other windows" \
	"a 0 0 490 600, b 700 0 300 420, c 700 420 300 180, d 490 0 210 600"

run "workspace 3"
open_window a
run "layout tabbed"
open_window b
# The height of the title bar depends on the font.
if [ "$(rects | cut -d' ' -f1,2,4)" != "b 0 1000" ]; then
	echo "FAIL: tabs are not split: got '$(rects)'"
	FAIL=1
fi

run "workspace 4"
run "auto_split toggle"
open_window a
open_window b
run "splitv"
open_window c
run "kill"
run '[title="b" workspace=4] focus'
run "move left"
expect "one move is enough to leave a split of one" \
	"a 500 0 500 600, b 0 0 500 600"

# Moving a group that holds a single group replaces it with its windows.
run "workspace 5"
open_window a
run "splitv"
open_window b
run "splith"
open_window c
run "splitv"
open_window d
run "focus parent; splith; focus parent; move up"
if ! kill -0 $PID; then
	echo "FAIL: moving a nested group stops swayng"
	exit 1
fi

# A window of a hidden scratchpad group has no workspace.
run "workspace 6"
open_window hidden
run "splitv"
open_window other
run "focus parent; floating enable; move scratchpad"
run '[title="hidden"] move left'
if ! kill -0 $PID; then
	echo "FAIL: moving a hidden window stops swayng"
	exit 1
fi

[ $FAIL = 0 ] && echo ok
exit $FAIL
