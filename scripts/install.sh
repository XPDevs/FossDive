#!/bin/sh
# Install FossDive from an unpacked release archive.
# Usage: ./install.sh            (installs to /usr/local/bin and /usr/local/share/fossdive)
#        PREFIX=$HOME/.local ./install.sh
set -eu

PREFIX=${PREFIX:-/usr/local}
BINDIR=${BINDIR:-$PREFIX/bin}
DATADIR=${DATADIR:-$PREFIX/share}
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

if [ ! -x "$HERE/fossdive" ]; then
    echo "install.sh: fossdive binary not found next to this script" >&2
    exit 1
fi
if [ ! -f "$HERE/assets/cursor.png" ]; then
    echo "install.sh: assets/cursor.png not found next to this script" >&2
    exit 1
fi

install -d "$BINDIR"
install -m 0755 "$HERE/fossdive" "$BINDIR/fossdive"
install -d "$DATADIR/fossdive"
install -m 0644 "$HERE/assets/cursor.png" "$DATADIR/fossdive/cursor.png"
echo "Installed $BINDIR/fossdive"
echo "Installed $DATADIR/fossdive/cursor.png"
