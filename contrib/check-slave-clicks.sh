#!/bin/bash
# Headless check that clicks reach the right place in a scaled slave whose
# window, subsurface and popup all redraw nonstop.
# Needs cc, wayland-scanner, libwayland-client, python3 with GTK 3 and jq.
# Usage: contrib/check-slave-clicks.sh [build-dir]
set -eu
BUILD=$(realpath "${1:-build}")
PROTOCOL=$(realpath "$(dirname "$0")/..")/subprojects/wlroots/protocol
PROTOCOL+=/wlr-virtual-pointer-unstable-v1.xml
TMP=$(mktemp -d)
trap 'kill $PID 2>/dev/null; rm -rf "$TMP"' EXIT
PID=

# A headless seat has no pointer, so this gives it one. It reads "m <x> <y>" to
# move and "c" to click.
wayland-scanner client-header "$PROTOCOL" "$TMP/pointer.h"
wayland-scanner private-code "$PROTOCOL" "$TMP/pointer.c"
cat >"$TMP/main.c" <<'EOC'
#include <stdio.h>
#include <string.h>
#include <wayland-client.h>
#include "pointer.h"
static struct zwlr_virtual_pointer_manager_v1 *manager;
static void global(void *data, struct wl_registry *registry, uint32_t name,
		const char *interface, uint32_t version) {
	if (!strcmp(interface, zwlr_virtual_pointer_manager_v1_interface.name)) {
		manager = wl_registry_bind(registry, name,
			&zwlr_virtual_pointer_manager_v1_interface, 1);
	}
}
static void global_remove(void *data, struct wl_registry *r, uint32_t name) {}
int main(int argc, char **argv) {
	struct wl_display *display = wl_display_connect(NULL);
	struct wl_registry *registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry,
		&(struct wl_registry_listener){global, global_remove}, NULL);
	wl_display_roundtrip(display);
	struct zwlr_virtual_pointer_v1 *pointer =
		zwlr_virtual_pointer_manager_v1_create_virtual_pointer(manager, NULL);
	FILE *input = fopen(argv[1], "r+");
	char line[64];
	while (fgets(line, sizeof(line), input)) {
		unsigned x, y;
		if (sscanf(line, "m %u %u", &x, &y) == 2) {
			zwlr_virtual_pointer_v1_motion_absolute(pointer, 0, x, y, 1000, 600);
		} else {
			zwlr_virtual_pointer_v1_button(pointer, 0, 0x110, 1);
			zwlr_virtual_pointer_v1_button(pointer, 0, 0x110, 0);
		}
		zwlr_virtual_pointer_v1_frame(pointer);
		wl_display_roundtrip(display);
	}
}
EOC
cc -o "$TMP/pointer" "$TMP/main.c" "$TMP/pointer.c" -I"$TMP" -lwayland-client

cat >"$TMP/window.py" <<'EOC'
import sys
import gi
gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, GLib, Gtk
log = open(sys.argv[2], "a", buffering=1)
def area(name, width, height):
    widget = Gtk.DrawingArea()
    widget.set_size_request(width, height)
    widget.add_events(Gdk.EventMask.BUTTON_PRESS_MASK)
    def pressed(_, event):
        if event.type == Gdk.EventType.BUTTON_PRESS:
            print("click", name, int(event.x), int(event.y), file=log)
        return True
    def draw(_, cr):
        cr.set_source_rgb(widget.get_frame_clock().get_frame_time() % 97 / 97, 0, 0)
        cr.paint()
    widget.connect("button-press-event", pressed)
    widget.connect("draw", draw)
    widget.add_tick_callback(lambda *_: widget.queue_draw() or True)
    return widget
window = Gtk.Window(title=sys.argv[1])
window.set_decorated(False)
window.connect("destroy", Gtk.main_quit)
main = area("main", 10, 10)
window.add(main)
window.show_all()
def children(*_):
    # a popover is a subsurface, a popup window with a parent an xdg_popup
    popover = Gtk.Popover(relative_to=main, modal=False,
        position=Gtk.PositionType.TOP)
    target = Gdk.Rectangle()
    target.x, target.y, target.width, target.height = 250, 350, 1, 1
    popover.set_pointing_to(target)
    sub = area("sub", 100, 80)
    popover.add(sub)
    popover.show_all()
    popup = Gtk.Window(type=Gtk.WindowType.POPUP, transient_for=window,
        type_hint=Gdk.WindowTypeHint.POPUP_MENU)
    popup.add(area("popup", 100, 80))
    popup.resize(100, 80)
    popup.realize()
    popup.move(250, 500)
    popup.show_all()
    def report():
        x, y = sub.translate_coordinates(main, 0, 0)
        print("sub", x, y, file=log)
        print("popup", *popup.get_window().get_position(), file=log)
    GLib.timeout_add(500, report)
if len(sys.argv) > 3:
    GLib.timeout_add(1500, children)
Gtk.main()
EOC

cat >"$TMP/config" <<'EOC'
output HEADLESS-1 resolution 1000x600
default_border none
animation_duration_ms 0
focus_follows_mouse no
master_outer_border 0
slave_scale 80
master_new_window slave
EOC
env -u WAYLAND_DISPLAY -u SWAYSOCK -u SWAYNGSOCK WLR_BACKENDS=headless \
	WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=gles2 \
	"$BUILD/sway/swayng" -c "$TMP/config" >"$TMP/log" 2>&1 &
PID=$!
SOCK=/run/user/$UID/swayng-ipc.$UID.$PID.sock
for _ in $(seq 100); do [ -S "$SOCK" ] && break; sleep 0.1; done
msg() { SWAYNGSOCK=$SOCK timeout 5 "$BUILD/swaymsg/swayngmsg" "$@"; }
run() { msg "$1" >/dev/null || true; sleep 0.2; }
wait_for() { for _ in $(seq 50); do "$@" && break; sleep 0.1; done; }

mkfifo "$TMP/pointer.in"
run "exec $TMP/pointer $TMP/pointer.in"
exec 9<>"$TMP/pointer.in"
# exec inherits the compositor's WAYLAND_DISPLAY, never the live session's
run "exec env GDK_BACKEND=wayland python3 $TMP/window.py master $TMP/master"
sleep 1
run "layout master"
run "exec env GDK_BACKEND=wayland python3 $TMP/window.py slave $TMP/slave children"
wait_for grep -qs ^popup "$TMP/slave"
read -r X Y < <(msg -t get_tree | jq -r \
	'[..|objects|select(.name? == "slave")][0].rect|"\(.x) \(.y)"')

FAIL=0
# click <surface> <x> <y of the surface in the window> <x> <y in the surface>
click() {
	local want hits
	: >"$TMP/slave"
	echo "m $((X + ($2 + $4) * 8 / 10)) $((Y + ($3 + $5) * 8 / 10))" >&9
	for _ in $(seq 40); do echo c >&9; sleep 0.013; done
	sleep 0.3
	# rounding to pixels of the screen can move a click by 2 units
	hits=$(awk -v name="$1" -v x="$4" -v y="$5" '$1 == "click" && $2 == name &&
		($3 - x) ^ 2 <= 4 && ($4 - y) ^ 2 <= 4' "$TMP/slave" | wc -l)
	if [ "$hits" != 40 ]; then
		echo "FAIL: $hits of 40 clicks at $4,$5 of the $1 surface, others at:" \
			"$(grep click "$TMP/slave" | sort | uniq -c | sort -rn | head -n 3 | xargs)"
		FAIL=1
	fi
}
read -r _ SUB_X SUB_Y < <(grep ^sub "$TMP/slave")
read -r _ POPUP_X POPUP_Y < <(grep ^popup "$TMP/slave")
click main 0 0 400 700
click sub "$SUB_X" "$SUB_Y" 5 5
click sub "$SUB_X" "$SUB_Y" 90 70
click popup "$POPUP_X" "$POPUP_Y" 5 5
click popup "$POPUP_X" "$POPUP_Y" 90 70

[ $FAIL = 0 ] && echo ok
exit $FAIL
