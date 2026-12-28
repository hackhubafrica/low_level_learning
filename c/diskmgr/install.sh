#!/usr/bin/env bash
# Build and install diskmgr.
#   ./install.sh            -> installs to ~/.local/bin (no sudo needed)
#   ./install.sh --system   -> installs to /usr/local/bin (uses sudo)
#   ./install.sh --uninstall [--system]
set -euo pipefail
cd "$(dirname "$0")"

SYSTEM=0
UNINSTALL=0
for a in "$@"; do
    case "$a" in
    --system) SYSTEM=1 ;;
    --uninstall) UNINSTALL=1 ;;
    -h | --help)
        sed -n '2,6p' "$0"
        exit 0
        ;;
    *)
        echo "Unknown option: $a" >&2
        exit 1
        ;;
    esac
done

if [ "$SYSTEM" -eq 1 ]; then
    BINDIR=/usr/local/bin
    SUDO=sudo
else
    BINDIR="$HOME/.local/bin"
    SUDO=""
fi

if [ "$UNINSTALL" -eq 1 ]; then
    $SUDO rm -f "$BINDIR/diskmgr"
    echo "Removed $BINDIR/diskmgr"
    exit 0
fi

command -v gcc >/dev/null 2>&1 || {
    echo "gcc not found. On Arch: sudo pacman -S base-devel" >&2
    exit 1
}

echo "Compiling..."
gcc -O2 -Wall -Wextra -o diskmgr diskmgr.c

echo "Installing to $BINDIR ..."
$SUDO install -d "$BINDIR"
$SUDO install -m 755 diskmgr "$BINDIR/diskmgr"

case ":$PATH:" in
*":$BINDIR:"*) echo "Done. Run: diskmgr scan" ;;
*)
    echo "Installed, but $BINDIR is not in your PATH."
    echo "Add this line to ~/.bashrc (or ~/.zshrc), then restart your shell:"
    echo "  export PATH=\"$BINDIR:\$PATH\""
    ;;
esac
