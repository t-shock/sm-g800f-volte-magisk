#!/system/bin/sh
# customize.sh - Magisk module installer for Samsung Galaxy S5 mini (SM-G800F) VoLTE

ui_print "============================================="
ui_print " Galaxy S5 mini (SM-G800F) VoLTE Enabler v1.1"
ui_print "============================================="

MODEL=$(getprop ro.product.model)
DEVICE=$(getprop ro.product.device)
API=$(getprop ro.build.version.sdk)
ui_print "- Model: $MODEL ($DEVICE), Android SDK: $API"

case "$MODEL$DEVICE" in
    *G800F*|*kminilte*) ;;
    *)
        abort "! This module is strictly for Samsung Galaxy S5 mini (SM-G800F / kminilte)."
        ;;
esac

if [ "$API" != "23" ]; then
    ui_print "! Warning: Tested on stock Android 6.0.1 (SDK 23). Proceeding with strict binary checks..."
fi

PATCHER="$MODPATH/tools/g800f_volte_patcher"
chmod 0755 "$PATCHER" "$MODPATH/system/bin/IPSecService"

# Helper: resolve untouched stock file via Magisk mirror when available
stock_file() {
    for base in /sbin/.magisk/mirror /debug_ramdisk/.magisk/mirror ""; do
        if [ -f "${base}$1" ]; then
            echo "${base}$1"
            return 0
        fi
    done
    return 1
}

# ---------------------------------------------------------
# 1. Patch stock audio.primary.universal3470.so systemlessly
# ---------------------------------------------------------
ui_print "- Patching audio HAL (AP VoLTE SAE routing)..."
SRC_HAL=$(stock_file /system/lib/hw/audio.primary.universal3470.so) || \
    abort "! Stock /system/lib/hw/audio.primary.universal3470.so not found!"
mkdir -p "$MODPATH/system/lib/hw"
if ! "$PATCHER" patch-audio "$SRC_HAL" "$MODPATH/system/lib/hw/audio.primary.universal3470.so"; then
    abort "! Audio HAL signature mismatch. Aborting safely without modifying /efs."
fi

# ---------------------------------------------------------
# 2. Patch CSC others.xml (or feature.xml) systemlessly
# ---------------------------------------------------------
ui_print "- Patching CSC VoLTE/IMS feature flags..."
CSC_FEAT_REL="/system/csc/others.xml"
SRC_FEAT=$(stock_file "$CSC_FEAT_REL")
if [ -z "$SRC_FEAT" ]; then
    CSC_FEAT_REL="/system/csc/feature.xml"
    SRC_FEAT=$(stock_file "$CSC_FEAT_REL")
fi
if [ -n "$SRC_FEAT" ]; then
    mkdir -p "$MODPATH/system/csc"
    DST_FEAT="$MODPATH$CSC_FEAT_REL"
    cp "$SRC_FEAT" "$DST_FEAT"
    # Inject any missing Samsung IMS 5.0 + Shannon RIL VoLTE tags before </FeatureSet>
    INJECT=""
    add_tag() {
        if ! grep -q "<$1>" "$DST_FEAT"; then
            INJECT="${INJECT}    <$1>$2</$1>\n"
        fi
    }
    add_tag "CscFeature_IMS_EnableIMS" "true"
    add_tag "CscFeature_IMS_EnableVoLTE" "true"
    add_tag "CscFeature_IMS_FrameworkVersion" "5.0"
    add_tag "CscFeature_RIL_SupportImsService" "TRUE"
    add_tag "CscFeature_RIL_SupportVolte" "TRUE"
    add_tag "CscFeature_RIL_SupportSrvcc" "TRUE"
    add_tag "CscFeature_RIL_SrvccRel" "10"
    add_tag "CscFeature_RIL_UseMpsForImsSetting" "TRUE"
    add_tag "CscFeature_RIL_SupportSmsFallbackForIms" "TRUE"
    add_tag "CscFeature_RIL_BlockUssdDuringVolteCall" "TRUE"
    if [ -n "$INJECT" ]; then
        awk -v ins="$INJECT" '
            /<\/FeatureSet>/ && !done {
                gsub(/\\n/, "\n", ins)
                printf "%s", ins
                done = 1
            }
            { print }
        ' "$DST_FEAT" > "$DST_FEAT.tmp" && mv "$DST_FEAT.tmp" "$DST_FEAT"
        ui_print "  Added VoLTE flags to $CSC_FEAT_REL"
    else
        ui_print "  VoLTE flags already present in $CSC_FEAT_REL"
    fi
else
    ui_print "! Warning: /system/csc/others.xml not found, skipping CSC feature patch."
fi

# ---------------------------------------------------------
# 3. Patch CSC customer.xml (IMS APN + IMSSetting)
# ---------------------------------------------------------
SRC_CUST=$(stock_file /system/csc/customer.xml)
if [ -n "$SRC_CUST" ]; then
    mkdir -p "$MODPATH/system/csc"
    DST_CUST="$MODPATH/system/csc/customer.xml"
    cp "$SRC_CUST" "$DST_CUST"
    NETNAME=$(sed -n 's/.*<NetworkName>\([^<]*\)<\/NetworkName>.*/\1/p' "$DST_CUST" | head -n 1)
    [ -z "$NETNAME" ] && NETNAME="IMS"

    if ! grep -q "<ProfIMS>" "$DST_CUST"; then
        awk -v net="$NETNAME" '
            /<NbNetProfile>[0-9]+<\/NbNetProfile>/ {
                match($0, /[0-9]+/)
                n = substr($0, RSTART, RLENGTH) + 1
                sub(/[0-9]+/, n)
            }
            /<NbProfile>[0-9]+<\/NbProfile>/ {
                match($0, /[0-9]+/)
                n = substr($0, RSTART, RLENGTH) + 1
                sub(/[0-9]+/, n)
            }
            /<\/ProfileHandle>/ && !p_done {
                print "        <ProfIMS>IMS</ProfIMS>"
                p_done = 1
            }
            /<\/Connections>/ && !c_done {
                print "      <Profile>"
                print "        <NetworkName>" net "</NetworkName>"
                print "        <Editable>no</Editable>"
                print "        <EnableStatus>enable</EnableStatus>"
                print "        <ProfileName>IMS</ProfileName>"
                print "        <Auth>none</Auth>"
                print "        <IpVersion>ipv4v6</IpVersion>"
                print "        <Protocol>http</Protocol>"
                print "        <MTUSize>1500</MTUSize>"
                print "        <PSparam>"
                print "          <APN>ims</APN>"
                print "        </PSparam>"
                print "      </Profile>"
                c_done = 1
            }
            { print }
        ' "$DST_CUST" > "$DST_CUST.tmp" && mv "$DST_CUST.tmp" "$DST_CUST"
        ui_print "  Added IMS profile to customer.xml ($NETNAME)"
    fi

    if ! grep -q "<IMSSetting>" "$DST_CUST"; then
        awk -v net="$NETNAME" '
            /<\/Settings>/ && !i_done {
                print "    <IMSSetting>"
                print "      <NbSetting>1</NbSetting>"
                print "      <Setting>"
                print "        <NetworkName>" net "</NetworkName>"
                print "        <Version>3.0</Version>"
                print "        <EnableIMS>true</EnableIMS>"
                print "        <VoLTE>"
                print "          <EnableVoLTE>true</EnableVoLTE>"
                print "          <EnableVoiceoverWIFI>false</EnableVoiceoverWIFI>"
                print "          <EnableVideocall>false</EnableVideocall>"
                print "          <EnableVoLTEindicator>true</EnableVoLTEindicator>"
                print "          <Voice_Domain_Preference_EUTRAN>imspsvoicepreferred</Voice_Domain_Preference_EUTRAN>"
                print "          <Emregencycall_Domain>cs</Emregencycall_Domain>"
                print "          <SRVCCversion>10</SRVCCversion>"
                print "          <SS_Domain_Preference>cs_only</SS_Domain_Preference>"
                print "          <SS_CSFBwithIMSerror>true</SS_CSFBwithIMSerror>"
                print "          <USSD_Domain_Preference>cs</USSD_Domain_Preference>"
                print "        </VoLTE>"
                print "      </Setting>"
                print "    </IMSSetting>"
                i_done = 1
            }
            { print }
        ' "$DST_CUST" > "$DST_CUST.tmp" && mv "$DST_CUST.tmp" "$DST_CUST"
        ui_print "  Added IMSSetting block to customer.xml ($NETNAME)"
    fi
fi

# ---------------------------------------------------------
# 4. Patch apns-conf.xml (add IPV4V6 ims APN for active SIM)
# ---------------------------------------------------------
SRC_APN=$(stock_file /system/etc/apns-conf.xml)
if [ -n "$SRC_APN" ]; then
    mkdir -p "$MODPATH/system/etc"
    DST_APN="$MODPATH/system/etc/apns-conf.xml"
    cp "$SRC_APN" "$DST_APN"
    NUM=$(getprop gsm.sim.operator.numeric 2>/dev/null | cut -d',' -f1)
    if [ ${#NUM} -ge 5 ]; then
        MCC=$(echo "$NUM" | cut -c1-3)
        MNC=$(echo "$NUM" | cut -c4-)
    else
        MCC="202"
        MNC="01"
    fi
    if ! grep -q "mcc=\"$MCC\" mnc=\"$MNC\".*apn=\"ims\"" "$DST_APN"; then
        awk -v mcc="$MCC" -v mnc="$MNC" '
            /<\/apns>/ && !done {
                print "  <apn carrier=\"IMS\" mcc=\"" mcc "\" mnc=\"" mnc "\" apn=\"ims\" type=\"ims\" protocol=\"IPV4V6\" roaming_protocol=\"IPV4V6\" />"
                done = 1
            }
            { print }
        ' "$DST_APN" > "$DST_APN.tmp" && mv "$DST_APN.tmp" "$DST_APN"
        ui_print "  Added IMS APN (MCC=$MCC MNC=$MNC) to apns-conf.xml"
    fi
fi

# ---------------------------------------------------------
# 5. Patch Shannon 222 Modem NV (/efs/nv_data.bin + .md5)
# ---------------------------------------------------------
ui_print "- Patching Shannon 222 modem NV (FGI03/06/07 + VoiceDomainPref)..."
if [ -f /efs/nv_data.bin ] && [ -f /efs/nv_data.bin.md5 ]; then
    if [ "$BOOTMODE" = "true" ]; then
        stop ril-daemon 2>/dev/null
        stop cpboot-daemon 2>/dev/null
        sleep 1
    fi
    if "$PATCHER" patch-nv /efs/nv_data.bin /efs/nv_data.bin.md5 /data/adb/g800f_volte_nv_backup; then
        restorecon /efs/nv_data.bin /efs/nv_data.bin.md5 2>/dev/null
        sync
        ui_print "  Modem NV patched cleanly (backup at /data/adb/g800f_volte_nv_backup)"
    else
        if [ "$BOOTMODE" = "true" ]; then
            start cpboot-daemon 2>/dev/null
            start ril-daemon 2>/dev/null
        fi
        abort "! Modem NV verification failed — left /efs untouched!"
    fi
    if [ "$BOOTMODE" = "true" ]; then
        start cpboot-daemon 2>/dev/null
        start ril-daemon 2>/dev/null
    fi
else
    abort "! /efs/nv_data.bin not found (is /efs mounted?)"
fi

# ---------------------------------------------------------
# 6. Permissions
# ---------------------------------------------------------
set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm "$MODPATH/system/bin/IPSecService" 0 0 0755 u:object_r:system_file:s0
set_perm "$MODPATH/tools/g800f_volte_patcher" 0 0 0755 u:object_r:system_file:s0
set_perm "$MODPATH/service.sh" 0 0 0755
set_perm "$MODPATH/uninstall.sh" 0 0 0755

ui_print "============================================="
ui_print " Done! Reboot to activate VoLTE."
ui_print "============================================="
