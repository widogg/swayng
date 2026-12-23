#!/bin/bash
# Headless check that ipc_buffer_limit decides when a client that does not read
# its replies is disconnected. Needs python3. Usage:
# contrib/check-ipc-buffer.sh [build-dir]
set -eu
BUILD=$(realpath "${1:-build}")
TMP=$(mktemp -d)
trap 'kill $PID 2>/dev/null; rm -rf "$TMP"' EXIT

# get_config returns the whole file, so padding makes each reply about 256 KiB.
python3 -c 'print(("#" * 63 + "\n") * 4096)' >"$TMP/config"

env -u WAYLAND_DISPLAY -u SWAYSOCK -u SWAYNGSOCK WLR_BACKENDS=headless \
	WLR_LIBINPUT_NO_DEVICES=1 WLR_RENDERER=pixman \
	"$BUILD/sway/swayng" -c "$TMP/config" >"$TMP/log" 2>&1 &
PID=$!
SOCK=/run/user/$UID/swayng-ipc.$UID.$PID.sock
for _ in $(seq 100); do [ -S "$SOCK" ] && break; sleep 0.1; done

python3 - "$SOCK" <<'EOC'
import socket
import struct
import sys

RUN_COMMAND, GET_VERSION, GET_CONFIG = 0, 7, 9


def connect():
    client = socket.socket(socket.AF_UNIX)
    client.settimeout(10)
    client.connect(sys.argv[1])
    return client


def send(client, kind, payload=b""):
    client.sendall(b"i3-ipc" + struct.pack("=II", len(payload), kind) + payload)


def receive(client):
    def read(size):
        data = b""
        while len(data) < size:
            chunk = client.recv(size - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    return read(struct.unpack("=6sII", read(14))[1])


def survives(mib):
    """Leave about that much unread, then read it all."""
    client = connect()
    try:
        for _ in range(mib * 4):
            send(client, GET_CONFIG)
        # Another client's reply shows that swayng is done with the requests.
        other = connect()
        for _ in range(mib * 4):
            send(other, GET_VERSION)
            receive(other)
        for _ in range(mib * 4):
            receive(client)
        return True
    except ConnectionError:
        return False


def command(text):
    client = connect()
    send(client, RUN_COMMAND, text.encode())
    return b'"success": true' in receive(client)


failed = False


def expect(what, got, want):
    global failed
    if got != want:
        print(f"FAIL: {what}: got {got}, want {want}")
        failed = True


expect("1 MiB with the default", survives(1), True)
expect("4 MiB with the default", survives(4), False)
expect("setting 16", command("ipc_buffer_limit 16"), True)
expect("12 MiB with a limit of 16", survives(12), True)
expect("20 MiB with a limit of 16", survives(20), False)
for value in ("0", "1025", "16MB", "x", ""):
    expect(f"setting '{value}'", command(f"ipc_buffer_limit {value}"), False)
expect("12 MiB after rejected values", survives(12), True)
sys.exit(failed)
EOC
kill -0 $PID
echo ok
