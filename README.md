# Samsung Galaxy S5 mini (SM-G800F) VoLTE Enabler — Magisk Module

Enables full two-way **AMR-WB HD Voice VoLTE** on rooted stock Android 6.0.1 firmware for the **Samsung Galaxy S5 mini (`SM-G800F` / `kminilte`, Exynos 3470 + Shannon 222 baseband)**.

Verified live on both **Cosmote Greece (`20201`, CSC `COS`)** and **Vodafone Greece (`20205`, `VGR`)** (incoming & outgoing HD Voice calls, QCI-1 dedicated EPS bearer, VoLTE status bar icon, reboot persistence). Dynamically adapts to **any SIM / carrier**, including carriers missing from Samsung's 2016 `imsservice.apk` profile database.

## Download

Grab the ready-to-flash **`SM-G800F_VoLTE_Magisk_v1.1.zip`** from the [Releases](../../releases) page.

## How It Works (Zero Proprietary Blobs Shipped)

Stock `SM-G800F` firmware has Samsung IMS 5.0 (`imsservice.apk`) preinstalled, but VoLTE fails at five separate layers. This module fixes all five cleanly and reversibly:

1. **Custom Netlink XFRM `IPSecService` ([src/ipsec_service.c](src/ipsec_service.c))**:
   - Stock `SM-G800F` omitted `/system/bin/IPSecService` even though `com.sec.imsservice` requires `/dev/socket/ipsec_socket` for IMS AKA IPsec (ESP transport mode) and kernel 3.4 already supports it.
   - Provides a ~33 KB static ARM32 daemon + `sepolicy.rule` that installs the 4 ESP transport SAs (`hmac(md5)`/`hmac(sha1)` + `cbc(des3_ede)`/`cbc(aes)`) and 8 TCP/UDP policies directly via kernel `NETLINK_XFRM`.
2. **Dynamic Shannon 222 Modem NV Patch ([src/g800f_volte_patcher.c](src/g800f_volte_patcher.c))**:
   - Verifies `/efs/nv_data.bin` `ERIG` header, `sum16` tail checksum, Samsung MD5 (`MD5(nv_data.bin + "Samsung_Android_RIL")`), and structural anchors (`UECAPA_UE_CATEGORY == 4`, `UECAPA_FEATURE_GRP_INDICAOR_PRESENT == 1`) before writing anything, and backs up the untouched NV to `/data/adb/g800f_volte_nv_backup/`.
   - Enables the 4 mandatory LTE VoLTE QCI-1 radio capability NV bytes disabled on stock `G800F`:
     - `UECAPA_FGI03 = 1` (5-bit RLC-UM SN / 7-bit PDCP SN)
     - `UECAPA_FGI06 = 1` (Prioritised bit rate)
     - `UECAPA_FGI07 = 1` (RLC-UM Unacknowledged Mode — required by LTE eNodeBs to establish a QCI-1 voice DRB)
     - `!SAEL3.SAE_VOICE_DOMAIN_PREF = 3` (IMS PS Voice Preferred)
   - Recomputes both the `ERIG` tail `sum16` and `/efs/nv_data.bin.md5` atomically.
3. **Dynamic Systemless Audio HAL Patch (`audio.primary.universal3470.so`)**:
   - Shannon 222 (`G800FXXU1CTK1`) does not implement CP-side `CPSAE` RTP (`IPC 16/09` returns `0x8003`), so VoLTE runs on Samsung's AP software voice engine (`SAE`, `enable_cp_audio_path=0`).
   - During install, `g800f_volte_patcher` pattern-patches the phone's **own** stock `/system/lib/hw/audio.primary.universal3470.so` into the Magisk overlay so VoLTE `CallState` (`& 0xf00`) does not lock the HAL into CP-modem voice mode (`waiting unsol event for call` / `basebandIN`). `SAE` then routes earpiece, speaker, and mic cleanly via `SecVoipout`/`MicRec`, while regular 2G/3G CS voice calls remain completely untouched.
4. **Dynamic Systemless CSC & APN Configuration (`customize.sh`)**:
   - Preserves your existing `others.xml` (or `feature.xml`), `customer.xml`, and `apns-conf.xml` and injects only missing Samsung IMS 5.0 / RIL VoLTE flags and the `ims` (`IPV4V6`) APN.
5. **Universal Carrier Auto-Provisioning on Boot (`service.sh`)**:
   - Detects the active SIM's MCC/MNC on every boot and automatically ensures an `IPV4V6` `ims` APN exists in `telephony.db`.
   - Checks `com.sec.ims.settings/match_profile_id`:
     - If a stock carrier `pdn=ims` profile exists under a different CSC `sales_code`, links it with `sales_code=allow_all` so it works regardless of your phone's CSC.
     - If no stock `pdn=ims` profile exists at all (e.g., **Vodafone Greece `20205`**, which launched VoLTE after 2016), creates a clean 3GPP VoLTE profile (`AKAv1-MD5`, IPsec enabled, `IPV4V6`, `lte:mmtel`) and links it with `sales_code=allow_all`.
   - Enforces `enable_cp_audio_path=0` (AP `SAE` voice engine) and `show_volte_regi_icon=1` (VoLTE status bar icon) on the active global profile and restarts `com.sec.imsservice` cleanly.

## Requirements

- **Device:** Samsung Galaxy S5 mini (`SM-G800F` / `kminilte`, Exynos 3470 + Shannon 222)
- **Firmware:** Rooted stock Android 6.0.1 (Marshmallow) with Magisk v20.4+ (tested on Magisk 25.0, build `G800FXXU1CVG5` / baseband `G800FXXU1CTK1`)
- **Carrier / SIM:** VoLTE provisioned on your SIM by your carrier (note: stock `SM-G800F` has no ePDG service, so VoWiFi is not supported).

## Installation

1. Make a standard EFS backup beforehand as good practice (the installer also automatically backs up `/efs/nv_data.bin` and `.md5` to `/data/adb/g800f_volte_nv_backup/`).
2. Open **Magisk Manager → Modules → Install from storage** and select `SM-G800F_VoLTE_Magisk_v1.1.zip`.
3. **Reboot.** VoLTE registers automatically ~30 seconds after boot.

## Uninstall

Remove the module in **Magisk Manager** and reboot. `uninstall.sh` safely reverts only the 4 VoLTE NV bytes on the live `/efs/nv_data.bin` (recomputing `sum16` and MD5) and removes all systemless overlays.

## Building From Source

Requires [Zig](https://ziglang.org/) 0.13+ (`zig cc` cross-compiles static ARMv7-A musl binaries with zero extra SDKs):

```sh
./build.sh v1.1
```

## License

MIT — see [LICENSE](LICENSE).
