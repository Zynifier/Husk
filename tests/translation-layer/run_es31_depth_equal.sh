#!/bin/bash
set -euo pipefail
R="$(cd "$(dirname "$0")/../.." && pwd)"; T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
clang -w -I"$R/src/translation-layer" -I"$R/src/translation-layer-next" "$R/tests/translation-layer/es31_depth_equal.c" \
    -Wl,-undefined,dynamic_lookup -framework QuartzCore -framework CoreFoundation -o "$T/t"
"$T/t"
