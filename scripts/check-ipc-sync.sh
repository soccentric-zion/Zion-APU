#!/usr/bin/env bash
# Fail if this repo's zp_proto.h differs from the peer repo's copy.
# usage: check-ipc-sync.sh [path-to-peer-header | URL]
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
PEER_NAME=$(basename "$HERE" | sed -e 's/Zion-RPU/Zion-APU/;t;s/Zion-APU/Zion-RPU/')
LOCAL="$HERE/lib/include/zion/apu/zp_proto.h"
PEER=${1:-https://raw.githubusercontent.com/soccentric-zion/${PEER_NAME}/master/lib/include/zion/rpu/zp_proto.h}
TMP=$(mktemp); trap 'rm -f "$TMP"' EXIT
if [[ "$PEER" == http* ]]; then curl -fsSL "$PEER" -o "$TMP"; else cp "$PEER" "$TMP"; fi
if diff -u "$TMP" "$LOCAL"; then echo "zp_proto.h in sync with ${PEER_NAME}"; else
    echo "ERROR: zp_proto.h differs from ${PEER_NAME}. Change both repos together." >&2; exit 1; fi
