#!/system/bin/sh
MODDIR=${0%/*}
PATCHER="$MODDIR/tools/g800f_volte_patcher"
BAKDIR="/data/adb/g800f_volte_nv_backup"

# Restore original 4 Shannon 222 NV bytes safely on uninstall
if [ -x "$PATCHER" ] && [ -f /efs/nv_data.bin ] && [ -f /efs/nv_data.bin.md5 ]; then
    stop ril-daemon 2>/dev/null
    stop cpboot-daemon 2>/dev/null
    sleep 1
    "$PATCHER" restore-nv /efs/nv_data.bin /efs/nv_data.bin.md5 "$BAKDIR" >/dev/null 2>&1
    restorecon /efs/nv_data.bin /efs/nv_data.bin.md5 2>/dev/null
    sync
    start cpboot-daemon 2>/dev/null
    start ril-daemon 2>/dev/null
fi
