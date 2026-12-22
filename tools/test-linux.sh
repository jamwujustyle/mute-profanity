#!/usr/bin/env bash
# Install, switch on, use and remove the C programs inside private folders only.
#
# Build and stage them first (`make stage`), then run this script. Every home
# folder, settings store, session bus and IBus daemon the checks touch is
# created under one temporary folder; systemd is replaced by a stand-in.
set -euo pipefail

task_root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
stage=${MUTE_STAGE:-$task_root/build/stage}
if [[ ! -x "$stage/bin/profanity" ]]; then
    printf 'The staged programs are missing from %s; run `make stage` first.\n' "$stage" >&2
    exit 1
fi
stage=$(realpath -- "$stage")
for dependency in dbus-run-session ibus-daemon gsettings timeout /usr/bin/python3; do
    if ! command -v "$dependency" >/dev/null 2>&1; then
        printf 'Missing system dependency: %s\n' "$dependency" >&2
        exit 1
    fi
done

test_root=$(mktemp -d /tmp/mute-linux-test.XXXXXXXX)
cleanup() {
    # Daemons the checks started record themselves here; none outlives the run.
    # Only a process whose command line names this folder is signalled.
    for record in "$test_root"/*/ibus.pid; do
        [[ -f "$record" ]] || continue
        daemon=$(<"$record")
        if grep -qaF -- "$test_root" "/proc/$daemon/cmdline" 2>/dev/null; then
            kill -KILL "$daemon" 2>/dev/null || true
        fi
    done
    rm -rf -- "$test_root"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# Nothing of the desktop this runs on is inherited: no display, no session
# bus, no IBus address, and a home folder of its own.
unset DISPLAY WAYLAND_DISPLAY IBUS_ADDRESS_FILE DBUS_SESSION_BUS_ADDRESS DBUS_STARTER_ADDRESS DBUS_STARTER_BUS_TYPE
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME GTK_IM_MODULE QT_IM_MODULE XMODIFIERS
export HOME="$test_root/home"
export XDG_RUNTIME_DIR="$test_root/runtime"
export IBUS_ADDRESS="unix:path=$test_root/no-ibus.sock"
export GSETTINGS_BACKEND=keyfile GIO_USE_VFS=local NO_AT_BRIDGE=1
export XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=GNOME
export LC_ALL=C.UTF-8 TZ=UTC
export MUTE_LINUX_TEST_ROOT="$test_root" MUTE_STAGE="$stage"
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"

cd -- "$task_root"
dbus-run-session -- timeout --signal=TERM --kill-after=2s 240s /usr/bin/python3 -m unittest \
    discover -s tests -p test_linux_programs.py -v
