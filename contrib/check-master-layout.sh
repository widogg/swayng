#!/bin/bash
# Headless check of the master layout: its shape, new windows, moves and the
# scale of the slaves.
# Needs python3 with GTK 3 and jq. Usage: contrib/check-master-layout.sh [build-dir]
set -eu
BUILD=$(realpath "${1:-build}")
TMP=$(mktemp -d)
trap 'kill $PID 2>/dev/null; rm -rf "$TMP"' EXIT

cat >"$TMP/config" <<'EOC'
output HEADLESS-1 resolution 1000x600
default_border none
animation_duration_ms 0
focus_follows_mouse no
auto_split on
master_outer_border 0
for_window [title="dialog"] floating enable
EOC

cat >"$TMP/window.py" <<'EOC'
import sys
import gi
gi.require_version("Gtk", "3.0")
from gi.repository import Gtk
def allocated(widget, size):
    with open(sys.argv[2], "w") as f:
        f.write(f"{size.width}x{size.height}")
window = Gtk.Window(title=sys.argv[1])
window.set_decorated(False)
window.connect("destroy", Gtk.main_quit)
window.connect("size-allocate", allocated)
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
# open_window <title> [GDK backend]
open_window() {
	# exec inherits the compositor's WAYLAND_DISPLAY, never the live session's
	run "exec env GDK_BACKEND=${2:-wayland} python3 $TMP/window.py $1 $TMP/$1.size"
	for _ in $(seq 50); do
		msg -t get_tree | grep -q "\"name\": \"$1\"" && break
		sleep 0.1
	done
	sleep 0.2
}

FAIL=0
check() {
	if [ "$2" != "$3" ]; then
		echo "FAIL: $1: got '$2', want '$3'"
		FAIL=1
	fi
}
# expect <what> <layout tree of the focused workspace, windows by name>
expect() {
	local got
	got=$(msg -t get_tree | jq -r '
		def show: if .pid? then .name
			else .layout + "[" + ([.nodes[]|show]|join(" ")) + "]" end;
		[..|objects|select(.type? == "workspace")
			|select([..|objects|select(.focused?)]|length > 0)][0]
		|[.nodes[]|show]|join(" ")') || got="no answer from swayng"
	check "$1" "$got" "$2"
}
# rect <window>
rect() {
	msg -t get_tree | jq -r --arg name "$1" '[..|objects|select(.pid? and
		.name == $name)][0].rect|"\(.x) \(.y) \(.width) \(.height)"'
}

run "layout master"
expect "an empty workspace has no master" ""
open_window a
run "layout master"
check "a lone master gets it all" "$(rect a)" "0 0 1000 600"
open_window b
expect "a new window becomes the master" "master[b splitv[a]]"
check "the master gets 65 percent" "$(rect b)" "0 0 650 600"
check "the slaves get the rest" "$(rect a)" "650 0 350 600"
check "a slave draws at 1 / 0.8 of its size" "$(cat "$TMP/a.size")" "438x750"
check "the master is not scaled" "$(cat "$TMP/b.size")" "650x600"
open_window c
expect "the old master goes first" "master[c splitv[b a]]"

run '[title="b"] focus'
open_window d
expect "a new window stays with the slaves" "master[c splitv[b d a]]"
run "slave_new_window end"
open_window e
expect "slave_new_window end" "master[c splitv[b d a e]]"
run "slave_new_window beginning"
open_window f
expect "slave_new_window beginning" "master[c splitv[f b d a e]]"
run "slave_new_window after; master_new_window slave"
run '[title="c"] focus'
open_window g
expect "master_new_window slave" "master[c splitv[f g b d a e]]"
run "master_new_window master"

run "master promote"
expect "promote swaps with the master" "master[g splitv[f c b d a e]]"
check "a promoted window loses its scale" "$(cat "$TMP/g.size")" "650x600"
run "move right"
expect "move right swaps with the active slave" "master[c splitv[f g b d a e]]"
run "move left"
expect "move left swaps with the master" "master[g splitv[f c b d a e]]"
run "resize set width 50 ppt"
check "the master can be resized" "$(rect g)" "0 0 500 600"
open_window dialog
run '[title="dialog"] kill'
run '[title="g"] kill'
expect "the first slave replaces the master" "master[f splitv[c b d a e]]"
check "it keeps the width" "$(rect f)" "0 0 500 600"

run '[title="c"] focus'
run "splith"
expect "slaves do not split" "master[f splitv[c b d a e]]"
run "layout stacking"
expect "slaves do not stack" "master[f splitv[c b d a e]]"
run "layout tabbed"
expect "slaves can be tabs" "master[f tabbed[c b d a e]]"
run "layout scrollv"
expect "slaves can scroll" "master[f scrollv[c b d a e]]"
run "move up"
expect "a slave can leave the layout" "c master[f scrollv[b d a e]]"
check "outside, it has no scale" "$(cat "$TMP/c.size")" "$(rect c | cut -d' ' -f3,4 | tr ' ' x)"
run "kill"
run "slave_scale 50"
run '[title="b"] focus'
check "slave_scale applies at once" "$(cut -dx -f1 "$TMP/b.size")" \
	"$(($(rect b | cut -d' ' -f3) * 2))"

run '[title="f"] focus'
run "focus parent; move container to workspace 2; workspace 2"
expect "the layout moves as a whole" "master[f scrollv[b d a e]]"
run "focus child; layout tabbed"
expect "another layout replaces it" "tabbed[f b d a e]"
run "layout master"
expect "and back" "master[f splitv[b d a e]]"

run "master_outer_border 3; master_outer_gaps 10"
check "the outline leaves a gap" "$(rect f | cut -d' ' -f1,2,4)" "10 10 580"
run "fullscreen"
check "fullscreen" "$(cat "$TMP/f.size")" "1000x600"
run "fullscreen"
run '[title="b"] focus; fullscreen'
check "a fullscreen slave has no scale" "$(cat "$TMP/b.size")" "1000x600"
run "fullscreen; floating enable; floating disable; move scratchpad; scratchpad show"

run "workspace 3"
for name in p q r; do open_window $name; run "border pixel 4"; done
run "layout master; master_outer_border 0; master_outer_gaps default"
check "the master and the slaves share one border" \
	"$(($(rect r | cut -d' ' -f3) - $(rect p | cut -d' ' -f1)))" 4
run "gaps inner current set 6"
check "the slaves have the inner gap between them" \
	"$(rect p; rect q)" "$(printf '647 6 347 291\n647 303 347 291')"
run '[title="p"] border none'
check "a window without a border keeps its content" \
	"$(rect p | cut -d' ' -f1)" "$(($(rect r | cut -d' ' -f3) + 6))"

run "workspace 4; slave_scale 50"
open_window x x11
open_window y
run "layout master"
size() { rect x | awk -v n="$1" '{print $3 * n "x" $4 * n}'; }
check "an X11 slave has no scale" "$(cat "$TMP/x.size")" "$(size 1)"
run "slave_scale_x11 yes"
check "slave_scale_x11 yes" "$(cat "$TMP/x.size")" "$(size 2)"
run "slave_scale_x11 no"
check "slave_scale_x11 no" "$(cat "$TMP/x.size")" "$(size 1)"

for name in a b d e f p q r x y; do run "[title=\"$name\"] kill"; done
if ! kill -0 $PID; then
	echo "FAIL: swayng stopped"
	exit 1
fi

[ $FAIL = 0 ] && echo ok
exit $FAIL
