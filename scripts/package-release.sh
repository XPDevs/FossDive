#!/bin/sh
# Package the prebuilt FossDive release archive and its SHA-256 checksum.
# Usage: sh scripts/package-release.sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"

VERSION=$(sed -n 's/^#define FOSSDIVE_VERSION "\(.*\)"$/\1/p' include/fossdive/fossdive.h | head -n 1)
if [ -z "$VERSION" ]; then
    echo "package-release: cannot read FOSSDIVE_VERSION from include/fossdive/fossdive.h" >&2
    exit 1
fi

BIN="build/release/fossdive"
if [ ! -x "$BIN" ]; then
    make -j"${JOBS:-$(nproc 2>/dev/null || echo 1)}"
fi

NAME="fossdive-${VERSION}-linux-x86_64"
DIST="$ROOT/dist"
STAGE="$DIST/$NAME"

rm -rf "$STAGE" "$DIST/$NAME.tar.gz"
mkdir -p "$STAGE/docs" "$STAGE/assets"
install -m 0755 "$BIN" "$STAGE/fossdive"
install -m 0755 scripts/install.sh "$STAGE/install.sh"
install -m 0644 assets/cursor.png "$STAGE/assets/cursor.png"
install -m 0644 README.md LICENSE CHANGELOG.md "$STAGE/"
install -m 0644 docs/README.md docs/CLI_REFERENCE.md docs/JSON_PROTOCOL.md \
    docs/CONFIGURATION.md docs/VIRTUAL_CURSOR.md docs/PERMISSIONS.md "$STAGE/docs/"

tar -C "$DIST" -czf "$DIST/$NAME.tar.gz" "$NAME"
rm -rf "$STAGE"
(cd "$DIST" && sha256sum "$NAME.tar.gz" > SHA256SUMS)

echo "Created dist/$NAME.tar.gz"
cat "$DIST/SHA256SUMS"
