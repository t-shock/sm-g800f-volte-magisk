#!/usr/bin/env sh
set -eu

VERSION="${1:-v1.0}"
OUT="SM-G800F_VoLTE_Magisk_${VERSION}.zip"
ZIG="${ZIG:-zig}"

echo "==> Building static ARM32 binaries with $ZIG..."
mkdir -p system/bin tools
"$ZIG" cc -target arm-linux-musleabi -mcpu=cortex_a7 -static -Os -Wall -Wextra \
    src/ipsec_service.c -o system/bin/IPSecService
"$ZIG" cc -target arm-linux-musleabi -mcpu=cortex_a7 -static -Os -Wall -Wextra \
    src/g800f_volte_patcher.c -o tools/g800f_volte_patcher

chmod 755 META-INF/com/google/android/update-binary \
    customize.sh service.sh uninstall.sh \
    system/bin/IPSecService tools/g800f_volte_patcher

echo "==> Packaging $OUT..."
rm -f "$OUT"
zip -r9 "$OUT" \
    META-INF \
    module.prop \
    customize.sh \
    service.sh \
    uninstall.sh \
    sepolicy.rule \
    README.md \
    LICENSE \
    system \
    tools

echo "==> Done: $OUT ($(ls -lh "$OUT" | awk '{print $5}'))"
