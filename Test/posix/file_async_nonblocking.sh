#!/bin/sh
# Usage: file_async_nonblocking.sh /path/to/ez
set -e
EZ="${1:-./build/ez}"
EZ="$(cd "$(dirname "$EZ")" && pwd)/$(basename "$EZ")"
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
cd "$WORK"
mkfifo ff
( sleep 2; echo hello > ff ) &
timeout 30 "$EZ" "$HERE/file_async_nonblocking.ez"
