#!/bin/bash
set -euo pipefail
R="$(cd "$(dirname "$0")/../.." && pwd)"; T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
clang -w -I"$R/src/translation-layer" -I"$R/src/translation-layer-next" "$R/tests/translation-layer/egl_uncapped.c" \
    -Wl,-undefined,dynamic_lookup -framework CoreFoundation -framework Foundation -o "$T/t"
"$T/t"
