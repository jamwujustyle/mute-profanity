#!/bin/sh
# Mute / Тише: download a release and install it for the current user.
#
#   wget -qO- https://github.com/jamwujustyle/mute-profanity/releases/latest/download/install.sh | sh
#
# Nothing is installed system-wide and sudo is never used. The app is copied
# to ~/.local/share/mute-profanity; this script and the download are not
# needed afterwards. Filtering stays off until you turn it on.
#
# Options (after "sh -s --" when piped):
#   --enable         also turn the filter on now
#   --version TAG    install one release, such as v0.3.0, instead of the latest
#   --dry-run        download, verify and unpack only, then say what would run
#   --help           show this text
set -eu

ARCHIVE=Mute-Linux.zip
CHECKSUMS=SHA256SUMS
PYTHON=/usr/bin/python3
PACKAGES="python3-gi gir1.2-gtk-3.0 gir1.2-ibus-1.0 ibus"

say() {
    printf '%s\n' "$*"
}

fail() {
    printf 'Mute installer: %s\n' "$*" >&2
    exit 1
}

usage() {
    cat <<'TEXT'
Mute / Тише: download a release and install it for the current user.

  wget -qO- https://github.com/jamwujustyle/mute-profanity/releases/latest/download/install.sh | sh

Options (after "sh -s --" when piped):
  --enable         also turn the filter on now
  --version TAG    install one release, such as v0.3.0, instead of the latest
  --dry-run        download, verify and unpack only, then say what would run
  --help           show this text

Nothing is installed system-wide and sudo is never used. Filtering stays off
until you turn it on with "profanity on" or from the Mute settings window.
TEXT
}

fetch() {
    # fetch URL FILE. With the default GitHub source only HTTPS is accepted.
    # Every downloader gives up on a stalled connection instead of hanging.
    if command -v curl >/dev/null 2>&1; then
        if [ "$secure" = 1 ]; then
            curl -fsSL --proto '=https' --tlsv1.2 --connect-timeout 20 --max-time 300 --retry 3 -o "$2" "$1"
        else
            curl -fsSL --connect-timeout 20 --max-time 300 --retry 3 -o "$2" "$1"
        fi
    elif command -v wget >/dev/null 2>&1; then
        if [ "$secure" = 1 ]; then
            wget -q --https-only --timeout=30 --tries=3 -O "$2" "$1"
        else
            wget -q --timeout=30 --tries=3 -O "$2" "$1"
        fi
    else
        "$PYTHON" -c 'import sys, urllib.request
with urllib.request.urlopen(sys.argv[1], timeout=30) as source, open(sys.argv[2], "wb") as target:
    target.write(source.read())' "$1" "$2"
    fi
}

main() {
    repository=${MUTE_REPOSITORY:-jamwujustyle/mute-profanity}
    version=latest
    enable=0
    dry_run=0
    while [ "$#" -gt 0 ]; do
        case "$1" in
            --enable) enable=1 ;;
            --dry-run) dry_run=1 ;;
            --version)
                [ "$#" -gt 1 ] || fail "--version needs a release tag such as v0.3.0"
                shift
                version=$1 ;;
            --version=*) version=${1#--version=} ;;
            -h|--help) usage; return 0 ;;
            *) fail "unknown option: $1 (try --help)" ;;
        esac
        shift
    done

    case "$version" in
        latest) ;;
        *[!A-Za-z0-9._-]*|"") fail "not a release tag: $version" ;;
        v[0-9]*) ;;
        *) fail "a release tag looks like v0.3.0, not $version" ;;
    esac
    case "$repository" in
        *[!A-Za-z0-9._/-]*|/*|*/|*/*/*|"") fail "not a GitHub repository: $repository" ;;
        */*) ;;
        *) fail "not a GitHub repository: $repository" ;;
    esac

    [ "$(uname -s)" = Linux ] || fail "this script installs the Linux version. For Windows, download Mute-Windows-x64.zip from https://github.com/$repository/releases"
    [ "$(id -u)" -ne 0 ] || fail "run it as your own user, without sudo: Mute is installed per user"
    [ -x "$PYTHON" ] || fail "$PYTHON is missing. Mute uses the system Python."
    command -v sha256sum >/dev/null 2>&1 || fail "sha256sum is missing; the download cannot be verified"

    if ! "$PYTHON" -c 'import gi
gi.require_version("IBus", "1.0")
gi.require_version("Gtk", "3.0")
from gi.repository import IBus, Gtk' >/dev/null 2>&1; then
        if [ "$dry_run" = 1 ]; then
            say "Note: system libraries are missing; a real install would stop here. Install them with:"
            say "  sudo apt install $PACKAGES"
        else
            fail "system libraries are missing. Install them and run this again:
  sudo apt install $PACKAGES"
        fi
    fi
    case "${XDG_CURRENT_DESKTOP:-}" in
        *GNOME*) ;;
        *) say "Note: automatic setup is made for Ubuntu GNOME 46 to 50; this desktop reports '${XDG_CURRENT_DESKTOP:-nothing}'." ;;
    esac

    if [ -n "${MUTE_DOWNLOAD_BASE:-}" ]; then
        # An explicitly chosen mirror or a local test server.
        base=${MUTE_DOWNLOAD_BASE%/}
        secure=0
    else
        base=https://github.com/$repository/releases
        secure=1
    fi
    if [ "$version" = latest ]; then
        source=$base/latest/download
    else
        source=$base/download/$version
    fi

    work=$(mktemp -d "${TMPDIR:-/tmp}/mute-install.XXXXXXXX")
    trap 'rm -rf -- "$work"' EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM

    say "Downloading Mute ($version) from $source"
    fetch "$source/$CHECKSUMS" "$work/$CHECKSUMS" || fail "could not download $CHECKSUMS. Is $version a published release?"
    fetch "$source/$ARCHIVE" "$work/$ARCHIVE" || fail "could not download $ARCHIVE"

    expected=$(awk -v name="$ARCHIVE" '$2 == name || $2 == "*" name { print $1; exit }' "$work/$CHECKSUMS")
    [ -n "$expected" ] || fail "$CHECKSUMS does not list $ARCHIVE"
    actual=$(sha256sum "$work/$ARCHIVE" | awk '{ print $1 }')
    [ "$expected" = "$actual" ] || fail "the download does not match its checksum; nothing was installed"

    "$PYTHON" -m zipfile -e "$work/$ARCHIVE" "$work/app" || fail "could not unpack $ARCHIVE"
    entry=$work/app/Mute-Linux/run.py
    [ -f "$entry" ] || fail "$ARCHIVE has an unexpected layout; nothing was installed"
    name=$("$PYTHON" "$entry" --version 2>/dev/null) || name=Mute

    installed=${XDG_DATA_HOME:-$HOME/.local/share}/mute-profanity/run.py
    upgrade=0
    [ -f "$installed" ] && upgrade=1

    if [ "$dry_run" = 1 ]; then
        say "Verified $name. Dry run: nothing was installed."
        say "Would run: $PYTHON run.py install"
        [ "$enable" = 1 ] && say "Would run: $PYTHON run.py enable"
        return 0
    fi

    "$PYTHON" "$entry" install || fail "installation did not finish; see the message above"
    if [ "$enable" = 1 ]; then
        "$PYTHON" "$entry" enable || fail "$name is installed, but the filter could not be turned on. Open Mute from the applications menu, or run: profanity on"
    fi

    say ""
    if [ "$enable" = 1 ]; then
        say "$name is installed and turned on."
    else
        say "$name is installed. It is not filtering yet."
        say "  Turn it on:   profanity on   (or open Mute from the applications menu)"
    fi
    say "  Check a word: profanity check assume"
    say "  Remove it:    profanity uninstall"
    if [ "$upgrade" = 1 ]; then
        say "An earlier version was replaced. Sign out and back in to load the new one everywhere."
    fi
    case ":$PATH:" in
        *":$HOME/.local/bin:"*) ;;
        *) say "The profanity command is in ~/.local/bin; open a new terminal if it is not found." ;;
    esac
}

# Everything runs from main, so a download that was cut short executes nothing.
main "$@"
