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

# Helper: extract integer value for a key from a single "Row: ..." line
get_col() {
    echo "$1" | tr ',' '\n' | grep "$2=" | head -n 1 | cut -d'=' -f2 | tr -d ' \r'
}

# Helper: configure a global settings row by name (AP audio path + VoLTE icon)
configure_global_by_name() {
    GNAME="$1"
    [ -z "$GNAME" ] && return
    ROW=$(content query --uri content://com.sec.ims.settings/global \
        --where "name='$GNAME'" --projection _id 2>/dev/null | grep "Row:" | head -n 1)
    GID=$(get_col "$ROW" "_id")
    if [ -n "$GID" ]; then
        content update --uri "content://com.sec.ims.settings/global/$GID" \
            --bind enable_cp_audio_path:i:0 \
            --bind show_volte_regi_icon:i:1 \
            --bind volte_regi_icon_id:s:"stat_notify_volte_service_avaliable" >/dev/null 2>&1
    fi
}

# 4. Provision IMS APN + VoLTE IMS profile for the active SIM MCC/MNC
NUM=$(getprop gsm.sim.operator.numeric 2>/dev/null | cut -d',' -f1 | tr -d ' \r')
SALES=$(getprop ro.csc.sales_code 2>/dev/null | tr -d ' \r')

if [ ${#NUM} -ge 5 ]; then
    MCC=$(echo "$NUM" | cut -c1-3)
    MNC=$(echo "$NUM" | cut -c4-)

    # 4a. Ensure an IPV4V6 IMS APN exists in telephony.db for this SIM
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

    # 4b. Check if match_profile_id already has a pdn=ims entry for this SIM + CSC/allow_all
    MATCH_ROW=$(content query --uri content://com.sec.ims.settings/match_profile_id \
        --where "mccmnc='$NUM' AND pdn='ims' AND (sales_code='$SALES' OR sales_code='allow_all')" \
        --projection profile_id:global_name 2>/dev/null | grep "Row:" | head -n 1)

    if [ -n "$MATCH_ROW" ]; then
        ACTIVE_GLOBAL=$(get_col "$MATCH_ROW" "global_name")
    else
        # Check if stock imsservice has a pdn=ims profile for this MCC/MNC under another sales_code
        ANY_ROW=$(content query --uri content://com.sec.ims.settings/match_profile_id \
            --where "mccmnc='$NUM' AND pdn='ims'" \
            --projection profile_id:global_name 2>/dev/null | grep "Row:" | head -n 1)

        if [ -n "$ANY_ROW" ]; then
            PID=$(get_col "$ANY_ROW" "profile_id")
            ACTIVE_GLOBAL=$(get_col "$ANY_ROW" "global_name")
            if [ -n "$PID" ] && [ -n "$ACTIVE_GLOBAL" ]; then
                content insert --uri content://com.sec.ims.settings/match_profile_id \
                    --bind pdn:s:"ims" \
                    --bind global_name:s:"$ACTIVE_GLOBAL" \
                    --bind opcode_start:i:-1 \
                    --bind opcode_end:i:-1 \
                    --bind profile_id:i:"$PID" \
                    --bind sales_code:s:"allow_all" \
                    --bind mccmnc:s:"$NUM" >/dev/null 2>&1
            fi
        else
            # No stock pdn=ims profile exists for this carrier (e.g. Vodafone GR 20205, Nova GR, etc.)
            # Create a clean 3GPP VoLTE profile and link it with sales_code=allow_all
            case "$NUM" in
                20205) ACTIVE_GLOBAL="VODAFONE-NL" ;;
                *)     ACTIVE_GLOBAL="OPEN" ;;
            esac
            PROF_NAME="Universal VoLTE $NUM"
            EXISTING=$(content query --uri content://com.sec.ims.settings/profile \
                --where "name='$PROF_NAME'" --projection id 2>/dev/null | grep "Row:" | head -n 1)
            NEW_PID=$(get_col "$EXISTING" "id")
            if [ -z "$NEW_PID" ]; then
                content insert --uri content://com.sec.ims.settings/profile \
                    --bind name:s:"$PROF_NAME" \
                    --bind mccmnc:s:"$NUM" \
                    --bind default_mccmnc:s:"$NUM" \
                    --bind pdn:s:"ims" \
                    --bind network:s:"lte" \
                    --bind network_enabled:s:"lte:true" \
                    --bind service:s:"lte:mmtel" \
                    --bind ipver:s:"ipv4v6" \
                    --bind transport:s:"both" \
                    --bind sip_port:i:5060 \
                    --bind pcscf_pref:i:0 \
                    --bind regi_algo:s:"AKAv1-MD5" \
                    --bind auth_algo:s:"both" \
                    --bind enc_algo:s:"all" \
                    --bind ipsec:i:1 \
                    --bind secure_client_port:i:5000 \
                    --bind secure_server_port:i:6000 \
                    --bind mtu_size:i:1300 \
                    --bind priority:i:0 \
                    --bind reg_enabled:i:1 \
                    --bind enabled:i:2 \
                    --bind rport:i:1 \
                    --bind emergency_support:i:0 \
                    --bind global:s:"$ACTIVE_GLOBAL" \
                    --bind sip_timer_1:i:2000 \
                    --bind sip_timer_2:i:16000 \
                    --bind sip_timer_4:i:17000 \
                    --bind sip_timer_a:i:2000 \
                    --bind sip_timer_b:i:128000 \
                    --bind sip_timer_c:i:180000 \
                    --bind sip_timer_d:i:32000 \
                    --bind sip_timer_e:i:2000 \
                    --bind sip_timer_f:i:128000 \
                    --bind sip_timer_g:i:2000 \
                    --bind sip_timer_h:i:128000 \
                    --bind sip_timer_i:i:17000 \
                    --bind sip_timer_j:i:128000 \
                    --bind sip_timer_k:i:17000 >/dev/null 2>&1
                EXISTING=$(content query --uri content://com.sec.ims.settings/profile \
                    --where "name='$PROF_NAME'" --projection id 2>/dev/null | grep "Row:" | head -n 1)
                NEW_PID=$(get_col "$EXISTING" "id")
            fi
            if [ -n "$NEW_PID" ]; then
                content insert --uri content://com.sec.ims.settings/match_profile_id \
                    --bind pdn:s:"ims" \
                    --bind global_name:s:"$ACTIVE_GLOBAL" \
                    --bind opcode_start:i:-1 \
                    --bind opcode_end:i:-1 \
                    --bind profile_id:i:"$NEW_PID" \
                    --bind sales_code:s:"allow_all" \
                    --bind mccmnc:s:"$NUM" >/dev/null 2>&1
            fi
        fi
    fi

    # 5. Force AP software voice engine (SAE) + VoLTE status bar icon on base & active global settings
    configure_global_by_name "default"
    configure_global_by_name "OPEN"
    configure_global_by_name "$ACTIVE_GLOBAL"
else
    configure_global_by_name "default"
    configure_global_by_name "OPEN"
fi

# 6. Restart com.sec.imsservice once so it binds to IPSecService, profile, and AP audio cleanly
IMSPID=$(ps | grep " com.sec.imsservice" | head -n 1 | while read u p rest; do echo "$p"; done)
if [ -n "$IMSPID" ]; then
    kill "$IMSPID" 2>/dev/null
fi
