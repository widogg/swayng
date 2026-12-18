#!/bin/bash
# Headless check of `resize move` borders on tiled and floating windows.
# Needs wezterm and jq. Usage: contrib/check-resize-move.sh [build-dir]
set -eu
BUILD=$(realpath "${1:-build}")
TMP=$(mktemp -d)
trap 'kill $PID 2>/dev/null; rm -rf "$TMP"' EXIT

cat >"$TMP/config" <<'EOF'
output HEADLESS-1 resolution 1000x600
default_border none
gaps inner 0
EOF

env -u WAYLAND_DISPLAY -u SWAYSOCK -u SWAYNGSOCK WLR_BACKENDS=headless \
	WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=gles2 \
	"$BUILD/sway/swayng" -c "$TMP/config" >"$TMP/log" 2>&1 &
PID=$!
SOCK=/run/user/$UID/swayng-ipc.$UID.$PID.sock
for _ in $(seq 50); do [ -S "$SOCK" ] && break; sleep 0.1; done
msg() { SWAYNGSOCK=$SOCK "$BUILD/swaymsg/swayngmsg" "$@"; }

# exec inherits the compositor's WAYLAND_DISPLAY, never the live session's
msg "exec wezterm start --always-new-process" >/dev/null
sleep 3
msg "exec wezterm start --always-new-process" >/dev/null
sleep 3

FAIL=0
# expect <command> <jq filter over the focused con> <wanted value>
expect() {
	msg "$1" >/dev/null || true
	sleep 0.3 # get_tree reports state only after the client acks
	local got
	got=$(msg -t get_tree \
		| jq -r "[..|select(.type?==\"con\" or .type?==\"floating_con\")
			|select(.focused)][0]|$2")
	if [ "$got" != "$3" ]; then
		echo "FAIL: '$1': $2 = $got, want $3"
		FAIL=1
	fi
}

# Right tile of two, each 500 wide.
expect "resize move right 50px" '.rect.width' 450
expect "resize move left 50px" '.rect.width' 500
expect "resize move left 50px" '.rect.width' 550
expect "focus left" '.rect.width' 450
expect "resize move right 50px" '.rect.width' 500
expect "resize move left 50px" '.rect.width' 450
# Lone tile in its column: no vertical neighbour, nothing moves.
expect "resize move up 50px" '.rect.height' 600
# Floating: right/bottom edge follows the key, origin stays.
expect "floating enable; resize set 400 300" '.rect.width' 400
expect "resize move left 50px" '.rect.width' 350
expect "resize move down 50px" '.rect.height' 350
expect "resize move width" '.rect.width' 350

[ $FAIL = 0 ] && echo ok
exit $FAIL
