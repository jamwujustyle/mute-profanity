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
#   --version TAG    install one release, such as v0.4.0, instead of the latest
#   --dry-run        download, verify and unpack only, then say what would run
#   --help           show this text
set -eu

CHECKSUMS=SHA256SUMS
PYTHON=/usr/bin/python3
PACKAGES="libgtk-3-0 libibus-1.0-5 ibus"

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
  --version TAG    install one release, such as v0.4.0, instead of the latest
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
    elif [ -x "$PYTHON" ]; then
        "$PYTHON" -c 'import sys, urllib.request
with urllib.request.urlopen(sys.argv[1], timeout=30) as source, open(sys.argv[2], "wb") as target:
    target.write(source.read())' "$1" "$2"
    else
        fail "curl or wget is needed for the download"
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
                [ "$#" -gt 1 ] || fail "--version needs a release tag such as v0.4.0"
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
        *) fail "a release tag looks like v0.4.0, not $version" ;;
    esac
    case "$repository" in
        *[!A-Za-z0-9._/-]*|/*|*/|*/*/*|"") fail "not a GitHub repository: $repository" ;;
        */*) ;;
        *) fail "not a GitHub repository: $repository" ;;
    esac

    [ "$(uname -s)" = Linux ] || fail "this script installs the Linux version. For Windows, download Mute-Windows-x64.zip from https://github.com/$repository/releases"
    [ "$(id -u)" -ne 0 ] || fail "run it as your own user, without sudo: Mute is installed per user"
    for tool in sha256sum tar gzip; do
        command -v "$tool" >/dev/null 2>&1 || fail "$tool is missing; the download cannot be verified and unpacked"
    done
    machine=$(uname -m)
    case "$machine" in
        x86_64|amd64) architecture=x86_64 ;;
        aarch64|arm64) architecture=aarch64 ;;
        *) fail "there is no download for this processor ($machine). Mute can be built from source: https://github.com/$repository/blob/master/BUILDING.md" ;;
    esac
    archive=Mute-Linux-$architecture.tar.gz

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

    # The download is unpacked and started from the user's own cache folder:
    # a temporary folder may be mounted so that programs cannot run from it.
    case "${XDG_CACHE_HOME:-}" in
        /*) cache=$XDG_CACHE_HOME ;;
        *) cache=$HOME/.cache ;;
    esac
    mkdir -p "$cache" 2>/dev/null || cache=${TMPDIR:-/tmp}
    work=$(mktemp -d "$cache/mute-install.XXXXXXXX")
    trap 'rm -rf -- "$work"' EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM

    say "Downloading Mute ($version) from $source"
    fetch "$source/$CHECKSUMS" "$work/$CHECKSUMS" || fail "could not download $CHECKSUMS. Is $version a published release?"
    fetch "$source/$archive" "$work/$archive" || fail "could not download $archive. A release before v0.4.0 is installed with its own install.sh."

    expected=$(awk -v name="$archive" '$2 == name || $2 == "*" name { print $1; exit }' "$work/$CHECKSUMS")
    [ -n "$expected" ] || fail "$CHECKSUMS does not list $archive"
    actual=$(sha256sum "$work/$archive" | awk '{ print $1 }')
    [ "$expected" = "$actual" ] || fail "the download does not match its checksum; nothing was installed"

    mkdir "$work/app"
    tar -xzf "$work/$archive" -C "$work/app" --no-same-owner || fail "could not unpack $archive"
    entry=$work/app/Mute-Linux/bin/profanity
    settings=$work/app/Mute-Linux/bin/mute-settings
    [ -f "$entry" ] && [ -x "$entry" ] && [ -x "$settings" ] || fail "$archive has an unexpected layout; nothing was installed"

    # Both programs must start here: they need this system's GTK 3 and IBus.
    name=Mute
    ready=1
    if started=$("$entry" --version 2>"$work/problem") && "$settings" --version >/dev/null 2>>"$work/problem"; then
        name=$started
    else
        ready=0
        problem=$(sed -n '1p' "$work/problem")
        if [ "$dry_run" = 1 ]; then
            say "Note: the programs do not start on this system; a real install would stop here."
            [ -z "$problem" ] || say "  $problem"
            say "  They need Ubuntu 24.04 or newer with: sudo apt install $PACKAGES"
        else
            fail "the programs do not start on this system; nothing was installed.
  ${problem:-No reason was given.}
  They need Ubuntu 24.04 or newer with these libraries:
  sudo apt install $PACKAGES"
        fi
    fi

    case "${XDG_DATA_HOME:-}" in
        /*) data=$XDG_DATA_HOME ;;
        *) data=$HOME/.local/share ;;
    esac
    upgrade=0
    if [ -e "$data/mute-profanity/bin/profanity" ] || [ -e "$data/mute-profanity/run.py" ]; then
        upgrade=1
    fi

    if [ "$dry_run" = 1 ]; then
        if [ "$ready" = 1 ]; then
            say "Verified $name. Dry run: nothing was installed."
        else
            say "Verified the download. Dry run: nothing was installed."
        fi
        say "Would run: profanity install"
        [ "$enable" = 1 ] && say "Would run: profanity on"
        return 0
    fi

    "$entry" install || fail "installation did not finish; see the message above"
    if [ "$enable" = 1 ]; then
        "$entry" on || fail "$name is installed, but the filter could not be turned on. Open Mute from the applications menu, or run: profanity on"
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
