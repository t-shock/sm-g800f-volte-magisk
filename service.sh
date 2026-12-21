#!/system/bin/sh
MODDIR=${0%/*}

# 1. Start self-daemonizing IPSecService (/dev/socket/ipsec_socket via NETLINK_XFRM)
if ! ps | grep -q "[I]PSecService"; then
    "$MODDIR/system/bin/IPSecService"
fi

# Wait for socket creation
i=0
while [ ! -S /dev/socket/ipsec_socket ] && [ $i -lt 30 ]; do
    sleep 1
    i=$((i + 1))
done

# 2. Wait for boot completion so telephony & IMS providers are ready
i=0
while [ "$(getprop sys.boot_completed)" != "1" ] && [ $i -lt 60 ]; do
    sleep 2
    i=$((i + 1))
done
sleep 5

# 3. Ensure VoLTE voicecall_type is enabled (0 = VoLTE ON)
VC=$(settings get system voicecall_type 2>/dev/null)
if [ -z "$VC" ] || [ "$VC" = "null" ]; then
    settings put system voicecall_type 0 2>/dev/null
fi

# 4. Ensure an IMS APN exists in telephony.db for the active SIM MCC/MNC
NUM=$(getprop gsm.sim.operator.numeric 2>/dev/null | cut -d',' -f1)
if [ ${#NUM} -ge 5 ]; then
    MCC=$(echo "$NUM" | cut -c1-3)
    MNC=$(echo "$NUM" | cut -c4-)
    HAS_IMS=$(content query --uri content://telephony/carriers \
        --where "numeric='$NUM' AND type='ims'" --projection _id 2>/dev/null | grep -c "Row:")
    if [ "$HAS_IMS" = "0" ]; then
        content insert --uri content://telephony/carriers \
            --bind name:s:"IMS" \
            --bind numeric:s:"$NUM" \
            --bind mcc:s:"$MCC" \
            --bind mnc:s:"$MNC" \
            --bind apn:s:"ims" \
            --bind type:s:"ims" \
            --bind protocol:s:"IPV4V6" \
            --bind roaming_protocol:s:"IPV4V6" \
            --bind carrier_enabled:i:1 \
            --bind sim_slot:i:0 \
            --bind sub_id:i:-1 >/dev/null 2>&1
    fi
fi

# 5. Force AP software voice engine (SAE) across IMS global settings (Shannon 222 lacks CP CPSAE)
for id in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do
    content update --uri "content://com.sec.ims.settings/global/$id" \
        --bind enable_cp_audio_path:i:0 >/dev/null 2>&1
done

# 6. Restart com.sec.imsservice once so it binds to IPSecService & AP audio cleanly
IMSPID=$(ps | grep " com.sec.imsservice" | head -n 1 | while read u p rest; do echo "$p"; done)
if [ -n "$IMSPID" ]; then
    kill "$IMSPID" 2>/dev/null
fi
