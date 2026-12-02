#!/usr/bin/env bash
# Fail if this repo's schema/zion_link.fbs differs from the peer repo's copy.
# usage: check-schema-sync.sh [path-to-peer-schema | URL]   (default: the peer repo's develop branch on GitHub)
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
PEER_NAME=$(basename "$HERE" | sed -e 's/Zion-RPU/Zion-APU/;t;s/Zion-APU/Zion-RPU/')
PEER=${1:-https://raw.githubusercontent.com/soccentric-zion/${PEER_NAME}/develop/schema/zion_link.fbs}
TMP=$(mktemp); trap 'rm -f "$TMP"' EXIT
if [[ "$PEER" == http* ]]; then curl -fsSL "$PEER" -o "$TMP"; else cp "$PEER" "$TMP"; fi
if diff -u "$TMP" "$HERE/schema/zion_link.fbs"; then echo "schema in sync with ${PEER_NAME}"; else
    echo "ERROR: schema/zion_link.fbs differs from ${PEER_NAME}. Change both repos together." >&2; exit 1; fi
