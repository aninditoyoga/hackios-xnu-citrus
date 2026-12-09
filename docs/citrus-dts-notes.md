# SM6115 (`citrus`) Device Tree Notes (Modem / Cellular / Wi-Fi / IPA)

Extracted from `citrus-assets/citrus.dtb` (merged from `crDroidAndroid-16.0-20261110-chime-v12.13.zip` `boot.img` + `dtbo.img`, decompiled via `dtc`).

## 1. Reserved Memory Regions

| Node | Base Address | Size | End Address | Phandle | Notes |
|---|---|---|---|---|---|
| `smem_region@46000000` | `0x46000000` | `0x200000` (2 MiB) | `0x46200000` | `0x68` | Qualcomm SMEM (`smem_mem`) |
| `modem_region@4ab00000` | `0x4ab00000` | `0x6900000` (105 MiB) | `0x51400000` | `0x82` | MPSS / Modem PIL region (`pil_modem_mem`) |
| `pil_video_region@51400000` | `0x51400000` | — | — | — | Video firmware (`pil_video_mem`) |
| `wlan_msa_region@51900000` | `0x51900000` | `0x100000` (1 MiB) | `0x51a00000` | `0x7d` | WCN3980 MSA region (`wlan_msa_mem`) |
| `cdsp_regions@51a00000` | `0x51a00000` | — | — | — | CDSP (`pil_cdsp_mem`) |

## 2. Modem Subsystem (`qcom,mss@6080000`)

- **Compatible:** `"qcom,pil-tz-generic"`
- **Reg:** `0x06080000`, size `0x100`
- **Firmware name:** `"modem"` (`memory-region = <0x82>` → `0x4ab00000`, size `0x6900000`)
- **PAS ID (`qcom,pas-id`):** `0x04` (`4`)
- **SMEM ID (`qcom,smem-id`):** `0x1a5` (`421`)
- **Sysmon / SSCTL:** `qcom,sysmon-id = 0x00`, `qcom,ssctl-instance-id = 0x12` (`18`)
- **Clocks / Regulator:** `"xo"`, proxy regulator `"vdd_cx"` (`<0x180 0x186a0>`)
- **Watchdog IRQ:** `qcom,wdog` GIC SPI `0x133` (`307`, edge rising)
- **SMP2P state (`qcom,force-stop`):** `master-kernel` (`0x84`, bit `0`)

## 3. APCS Mailbox & IPC

- **APCS Mailbox (`mailbox@0f111000`, phandle `0x6c`):**
  - **Compatible:** `"qcom,bengal-apcs-hmss-global"`
  - **Reg:** `0x0f111000`, size `0x1000`
- **RPM Msg RAM (`memory@045f0000`, phandle `0x6b`):**
  - **Compatible:** `"qcom,rpm-msg-ram"`
  - **Reg:** `0x045f0000`, size `0x7000`
- **`rpm-glink`:**
  - **Compatible:** `"qcom,glink-rpm"`
  - **IRQ:** GIC SPI `0xc2` (`194`, edge rising)
  - **Mailbox:** `<0x6c 0x00>` (APCS doorbell `0`)

## 4. `qcom,smp2p-modem`

- **Compatible:** `"qcom,smp2p"`
- **`qcom,smem`:** `<0x1b3 0x1ac>` (`435` outbound, `428` inbound)
- **IRQ:** GIC SPI `0x46` (`70`, edge rising)
- **Mailbox:** `<0x6c 0x0e>` (APCS `0x0f111000`, doorbell `14`)
- **PIDs:** `qcom,local-pid = 0`, `qcom,remote-pid = 1`
- **Sub-entries:**
  - `master-kernel` (`0x84`) — outbound
  - `slave-kernel` (`0x83`) — inbound IRQ controller
  - `ipa` (`0x8b` out / `0x8c` in)
  - `wlan` (`0x7f` in: `qcom,smp2p-force-fatal-error`, `qcom,smp2p-early-crash-ind`)

## 5. `qcom,glink` (`modem` & `adsp` Edges)

- **`modem` edge (`qcom,glink-label = "mpss"`, `phandle 0x6d`):**
  - `qcom,remote-pid = 0x01`, `transport = "smem"`, `label = "modem"`
  - `mboxes = <0x6c 0x0c>` (APCS `0x0f111000`, doorbell `12` / `0x0c`, `"mpss_smem"`)
  - `interrupts`: GIC SPI `0x44` (`68`, edge rising)
  - Channels:
    - `"IPCRTR"` (`qcom,modem_qrtr`, `qcom,intents = <0x800 5 0x2000 3 0x4400 2>`)
    - `"DS"` (`qcom,intents = <0x4000 2>`)
    - `"fastrpcglink-apps-dsp"` (`qcom,intents = <0x64 0x40>`)
    - `"glink_ssr"` (`notify-edges = <0x6e 0x6f>`)
- **`adsp` edge (`qcom,glink-label = "lpass"`, `phandle 0x6e`):**
  - `qcom,remote-pid = 0x02`, `transport = "smem"`, `label = "adsp"`
  - `mboxes = <0x6c 0x08>` (APCS `0x0f111000`, doorbell `8`, `"adsp_smem"`)
  - `interrupts`: GIC SPI `0x115` (`277`, edge rising)

## 6. `qcom,ipa@0x5800000` & `qcom,ipa_fws`

- **`qcom,ipa@0x5800000` (`phandle 0x24b`):**
  - `reg`: `ipa-base = 0x05800000` (size `0x34000`), `gsi-base = 0x05804000` (size `0x28000`)
  - `interrupts`: `ipa-irq` GIC SPI `0x101` (`257`), `gsi-irq` GIC SPI `0x103` (`259`)
  - `qcom,ipa-hw-ver = 0x10` (`16`), `qcom,ee = 0`, `qcom,arm-smmu`, `qcom,ipa-wdi2`, `qcom,ipa-wdi2_over_gsi`
  - SMP2P IPA: `ipa-smp2p-out` (`0x8b`), `ipa-smp2p-in` (`0x8c`)
- **`qcom,ipa_fws`:**
  - `compatible = "qcom,pil-tz-generic"`, `qcom,pas-id = 0x0f` (`15`), `qcom,firmware-name = "ipa_fws"`

## 7. WCN3980 Wi-Fi (`qcom,icnss@C800000`, `phandle 0x241`)

- **Compatible:** `"qcom,icnss"`
- **Reg:** `membase = 0x0c800000` (size `0x800000`), `smmu_iova_ipa = 0xb0000000` (size `0x10000`)
- **IRQ:** 12 GIC SPIs `0x166`–`0x171` (`358`–`369`, level high)
- **MSA Fixed Region:** `wlan_msa_region@51900000` (`0x100000`)
- **IOMMU:** `<0x18 0x1a0 0x01>`, `qcom,iommu-dma-addr-pool = <0xa0000000 0x10000000>`

