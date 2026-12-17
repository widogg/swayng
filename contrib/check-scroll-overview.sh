#!/bin/bash
# Headless check of the scroll layouts and the overview.
# Needs python3 with GTK 3 and jq. Usage: contrib/check-scroll-overview.sh [build-dir]
set -eu
BUILD=$(realpath "${1:-build}")
TMP=$(mktemp -d)
trap 'kill $PID 2>/dev/null; rm -rf "$TMP"' EXIT

cat >"$TMP/config" <<'EOC'
output HEADLESS-1 resolution 1000x600
default_border pixel 2
gaps inner 4
animation_duration_ms 0
focus_follows_mouse no
EOC

cat >"$TMP/window.py" <<'EOC'
import gi
gi.require_version("Gtk", "3.0")
from gi.repository import Gtk
window = Gtk.Window(title="check")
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
windows() {
	msg -t get_tree | jq -c "[..|objects|select(.pid? and .app_id?)]|$1"
}
open_window() {
	local count
	count=$(windows length)
	# exec inherits the compositor's WAYLAND_DISPLAY, never the live session's
	run "exec env GDK_BACKEND=wayland python3 $TMP/window.py"
	for _ in $(seq 50); do
		[ "$(windows length)" -gt "$count" ] && break
		sleep 0.1
	done
	sleep 0.2
}
pointer() { msg "seat - cursor $*" >/dev/null || true; }

FAIL=0
# expect <what> <jq filter over the windows, oldest first> <wanted value>
expect() {
	local got
	got=$(windows "$2") || got="no answer from swayng"
	if [ "$got" != "$3" ]; then
		echo "FAIL: $1: $2 = $got, want $3"
		FAIL=1
	fi
}

for _ in 1 2 3; do open_window; done
WIDTH=$(msg -t get_workspaces | jq '.[0].rect.width')
FULL=$(msg -t get_workspaces | jq '.[0].rect.height')

run "layout scrollh"
expect "windows that fit need no bar" '.[2].rect.height + .[2].deco_rect.height' "$FULL"
expect "a pixel border gets a title bar" '.[2].deco_rect.height > 0' true

run "scroll_presets 0.5 1"
for con in $(windows '.[].id'); do run "[con_id=$con] focus; scroll preset next"; done
expect "halves tile with the gap" "(.[1].rect.x - .[0].rect.x) * 2 - 4" "$WIDTH"
expect "the bar shows on overflow" '.[2].rect.height + .[2].deco_rect.height' "$((FULL - 24))"

run "resize shrink width 100px"
expect "resize leaves siblings alone" '.[1].rect.width - .[2].rect.width' 100
run "resize grow width 100px"
expect "resize grows back" '.[1].rect.width - .[2].rect.width' 0

X=$(windows '.[2].rect.x')
run "scroll prev page"
expect "scroll prev moves away" ".[2].rect.x > $X" true
# The bar is 24px thick, its icons are 4px apart.
BAR=$(msg -t get_workspaces | jq -r '.[0].rect|"\(.x + 40) \(.y + .height - 12)"')
pointer set $BAR; pointer press button1; pointer release button1; sleep 0.2
expect "a click on an icon focuses its window" '.[1].focused' true
run "[con_id=$(windows '.[2].id')] focus"
expect "focus brings the focused window back" '.[2].rect.x' "$X"

run "layout toggle split"
expect "toggle split leaves the scroll" '[.[].rect.x] | min >= 0' true

# A scroll outlines itself only beside other windows: 2px and the 4px gap.
run "layout splith"
run "[con_id=$(windows '.[2].id')] focus"
run "splitv"
run "layout scrollv"
GROUP='.[2].rect.height + .[2].deco_rect.height'
expect "a scroll beside windows has an outline" "$GROUP" "$((FULL - 12))"
run "scroll_border 0"
expect "the outline can be disabled" "$GROUP" "$FULL"
run "scroll_border 2"
run "scroll_gaps 20"
expect "scroll_gaps sets the space inside the outline" "$GROUP" "$((FULL - 40))"
for bad in -1 1001 20px x '""'; do run "scroll_gaps $bad"; done
expect "bad scroll_gaps values change nothing" "$GROUP" "$((FULL - 40))"
run "scroll_gaps 0"
expect "scroll_gaps 0 puts the windows over the outline" "$GROUP" "$FULL"
run "scroll_gaps 6"

# The two groups stack, so the drop lands on the workspace that is gone.
run "workspace 2"
open_window
LAST=$(windows '.[]|select(.focused).id')
run "workspace 1"
run "layout tabbed"
run "overview enable all"
run "[con_id=$LAST] move container to workspace 1"
pointer set 500 150; pointer press button1; pointer set 500 200
pointer set 500 450; pointer release button1
expect "drop where a workspace was" length 4
run "overview disable"

run "create_output"
run "focus output HEADLESS-2"
run "overview enable"
run "output HEADLESS-2 unplug"
pointer set 100 100; pointer press button1; pointer release button1
expect "the overview's output is unplugged" length 4

# Two halves: the one left behind fills the scroll, one made short stays short.
run "workspace 3"
run "layout splitv"
open_window
KEPT=$(windows '.[]|select(.focused).id')
open_window
run "layout scrollv"
run "move container to workspace 4"
KEPT_HEIGHT=".[]|select(.id == $KEPT)|.rect.height + .deco_rect.height"
expect "a window that leaves leaves no hole" "$KEPT_HEIGHT" "$FULL"
run "[con_id=$KEPT] focus"
run "resize shrink height 100px"
expect "a shortened window stays short" "$KEPT_HEIGHT" "$((FULL - 100))"

# Below tabs windows have no gaps, except in an outlined scroll.
run "workspace 5"
run "layout splith"
open_window
open_window
run "splitv"
run "layout tabbed"
open_window
run "splitv"
run "layout scrollv"
open_window
TILES="[.[]|select(.rect.width > 0)]|.[-2:]"
expect "an outlined scroll in tabs keeps the gap" \
	"$TILES|.[1].rect.y - .[1].deco_rect.height - .[0].rect.y - .[0].rect.height" 4

# A reload reads title_align while the font still has its default size.
printf 'title_align center\nfont monospace 20\n' >>"$TMP/config"
run "workspace 6"
run "layout scrollv"
for _ in 1 2 3; do
	open_window
	run "resize set height 100 ppt"
done
run "reload"
# Only the top rows of the second title bar show.
run "scroll prev 5000"
run "scroll next 12"
run "reload"
if ! kill -0 $PID; then
	echo "FAIL: a reload with a cut title bar stops swayng"
	exit 1
fi

[ $FAIL = 0 ] && echo ok
exit $FAIL
