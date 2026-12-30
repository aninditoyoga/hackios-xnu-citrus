# HackiOS — XNU kernel

**HackiOS** boots Apple's open-source **XNU kernel** (`xnu-8796.121.2`, the kernel of iOS 16.5) on Android phone
hardware and runs the **unmodified iOS 16.5 user space** on top of it: launchd → backboardd → SpringBoard →
apps. Our own EFI loader, our own replacements for Apple's closed drivers, a UEFI port, and a Linux Wi-Fi driver
on a compatibility layer make that possible.

It runs in two places:

- **POCO M3 (citrus, Qualcomm SM6115 / Snapdragon 662)** — nothing is flashed: the UEFI is started with `fastboot boot`,
  the whole system lives in RAM, and after a reboot the phone is back in Android (also supports **POCO X5 Pro 5G / redwood**);
- **QEMU** (`virt`, aarch64) — the same thing on any Linux computer, no phone needed.

This repository is half of the project:

| Repository | What |
|---|---|
| **hackios-xnu-kernel** (this one) | XNU patches, the EFI loader, the UEFI port, Wi-Fi, QEMU scripts, `xl`, prebuilt kernel/loader/UEFI, `common/` scripts |
| [hackios-xnu-userland](https://github.com/oosexgang/hackios-xnu-userland) | our init, injected libraries, launchd jobs, the APFS image builder, the scripts that take iOS out of Apple's IPSW, Metal/Mesa work |

> **No Apple files are in either repository.** `ios165/fetch.sh` downloads the iOS 16.5 IPSW from Apple's own CDN
> to *your* machine and extracts what is needed there. HackiOS is an independent research project by OOSEX GANG and
> is not affiliated with, authorised or endorsed by Apple Inc. iOS, iPhone and Apple are trademarks of Apple Inc.

<p>
<img src="docs/lockscreen.jpg" width="190" alt="Lock screen">
<img src="docs/homescreen.jpg" width="190" alt="Home screen">
<img src="docs/control-center.jpg" width="190" alt="Control Center">
<img src="docs/settings.jpg" width="190" alt="Settings">
</p>

Photographed on the phone, the Adreno GPU drawing (`gpu=1`). More in [Screenshots](#screenshots).

## iOS 27 (`xnu-12377.121.6`) — `ios27` branch

Branch `ios27` ports Scion's **iOS 27 (`xnu-12377.121.6`, Darwin Kernel Version 25.5.0)** kernel line to **POCO M3 (`citrus`, Qualcomm SM6115)**:

- **Kernel (`DEVELOPMENT_ARM64_CITRUS`)**: built on Linux/WSL (`clang` + `xnu-deps`) via `xnu/line.sh apply ios27`. Uses **4 KB hardware page tables** (`ARM_PGSHIFT=12`, `!__ARM_16K_PG__`) for ARMv8.0 Cortex-A53/A73 (`TGran16=0`, `__ARM_PAN_AVAILABLE__=0`), GICv3, PSCI SMP (`SweetCPU` + `psci_smp.c`), `SweetPlatformExpert` (`device-tree` fallback + `xiaomi,citrus`), and `SWEET HFS`.
- **QEMU verification (`-cpu cortex-a53` & `-cpu cortex-a76`)**:
  - SMP 4-core verified (`SWEET CPU: 4/4 CPUs initialized, SGI1 verified`, `VAYU SMP TEST: 4/4 CPUs PASS` with `cpus=4 vayu27=1 vayu_smp=1 vayu_smp_test=1`).
  - Minimal HFS+ rootfs (`citrus-rootfs-ios27.hfs`, `rd=md0`) boots to PID 1 (`/sbin/launchd` bring-up `init` + `/bin/hello` + `/bin/child`, passing `fork`, `exec`, `pipe`, 300 KB file `mmap`, and `devfs`).
- **Full iOS 27 userland (`root-full.img`)**: `mach.development.citrus`, `loader.efi` (with `DeviceTree.n104ap.im4p`), minimal HFS+ rootfs (`citrus-rootfs-ios27.hfs`), and `.dmg.aea` decryption (`ipsw fw aea`) work on Linux/WSL; assembling the full 32 GiB HFSX `root-full.img` with SpringBoard and compiled overlay (`sbca.dylib`) via Scion's `tools/ios27/s9/` scripts requires macOS (`hdiutil`, `newfs_hfs`, and Xcode).

### Building iOS 27 on Linux / WSL

1. **Kernel (`mach.development.citrus`)**:
   ```sh
   bash xnu/line.sh apply ios27
   # build with xnu-deps + xnu-clang (MACHINE_CONFIGS=CITRUS KERNEL_CONFIGS=DEVELOPMENT)
   ```
2. **Download & decrypt iOS 27 IPSW (`iPhone12,1`, build `24B156` / `24A446`)**:
   - Download `iPhone12,1_27.2.1_24B156_Restore.ipsw` from Apple (via `ipsw download ipsw --device iPhone12,1 --build 24B156` or https://ipsw.me/iPhone12,1).
   - Extract `DeviceTree.n104ap.im4p`, `appos.dmg` (`141-08824-252.dmg`), and decrypt `os.dmg.aea` (`141-08279-223.dmg.aea`) + `systemos.dmg.aea` (`141-10128-235.dmg.aea`) natively on Linux/WSL using `blacktop/ipsw`:
     ```sh
     ipsw extract --dmg sys --output ios27-inputs iPhone12,1_27.2.1_24B156_Restore.ipsw
     ipsw extract --dmg fs  --output ios27-inputs iPhone12,1_27.2.1_24B156_Restore.ipsw
     ipsw fw aea ios27-inputs/24B156__iPhone12,1/141-10128-235.dmg.aea --output ios27-inputs
     ipsw fw aea ios27-inputs/24B156__iPhone12,1/141-08279-223.dmg.aea --output ios27-inputs
     mv ios27-inputs/141-10128-235.dmg ios27-inputs/systemos.dmg
     mv ios27-inputs/141-08279-223.dmg ios27-inputs/os.dmg
     ```
   - Rebuild `xnuloader/loader.efi` with genuine iOS 27 `DeviceTree.n104ap.im4p` identity:
     ```sh
     cd xnuloader && bash mkidentity.sh /path/to/DeviceTree.n104ap.im4p && bash build.sh
     ```
   - Note: Linux/WSL can build the minimal HFS+ bring-up rootfs (`citrus-rootfs-ios27.hfs` + `out/citrus-boot-ios27.img`), but cannot run Scion's `build-root.sh` directly because WSL2 lacks `hdiutil`/`newfs_hfs` and Xcode (`iPhoneOS` SDK) for `sbca.dylib`.

### Building Full iOS 27 Rootfs (`root-full.img`) on macOS

- **Requirements**: macOS 14+ (`/usr/bin/aea`, `hdiutil`, `newfs_hfs`), `blacktop/ipsw`, and **Xcode** (**Xcode 16.4** on macOS Sequoia 15.3+, or **Xcode 16.2** / **15.4** on macOS Sonoma 14.x with `DEVELOPER_DIR` set).
- **Steps** (`tools/ios27/s9/*` lives in [`Scion-Project/scion-kernel`](https://github.com/Scion-Project/scion-kernel), not in this repository; clone it on macOS and reuse `os.dmg`, `systemos.dmg`, `appos.dmg` decrypted on Linux/WSL or start from the `.ipsw`):
  ```sh
  # 0. Clone Scion (contains tools/ios27/s9/*):
  git clone --depth 1 https://github.com/Scion-Project/scion-kernel.git
  cd scion-kernel

  # 1. If starting from .ipsw on macOS:
  bash tools/ios27/s9/fetch-apple-inputs.sh /path/to/iPhone12,1_27.2.1_24B156_Restore.ipsw inputs

  # 2. Mount SystemOS read-only and prepare private cache/overlay inputs:
  mkdir -p mnt_sys
  hdiutil attach -readonly -nobrowse -imagekey diskimage-class=CRawDiskImage -mountpoint mnt_sys inputs/systemos.dmg
  bash tools/ios27/s9/prepare-root-inputs.sh mnt_sys/System/Library/Caches/com.apple.dyld /path/to/overlay
  hdiutil detach mnt_sys

  # 3. Build the 32 GiB HFSX full rootfs (~20 GiB used):
  sudo DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer bash tools/ios27/s9/build-root.sh inputs
  # Output: tools/ios27/fullroot/out/root-full.img (+ root-full.img.inject)
  ```

## What works

### POCO M3 (`citrus`, SM6115) — Native UFS 2.1 Dual-Boot Status

- **Native UFS 2.1 (`ufshc@4804000`) via `HALIOMMUDxe` (`ufs_ldr_iommu=1 ufs_citrus_native=1 ufs_root=1`)**:
  - GPT parsed cleanly on hardware: `ios_sys` (`sda12`, 4.0 GiB) and `ios_data` (`sda13`, 16.0 GiB).
  - Direct root boot from `/dev/ufs_ios_sys` **without uploading the 2.4 GB `system.apfs` to RAM** (only `root-oslog.apfs` is loaded as `/dev/md0`, redirected from `stage0`'s `/dev/md1` mount under `ufs_root=1`).
  - **Free/available RAM**: **`~2444 MB` available** (`2139 MB` free + `305 MB` files) vs ~302 MB in RAM boot.
  - **Full iOS 16.5 SpringBoard verified** on hardware (`Dismissing boot logo` → `systemShellDidFinishLaunching` → `didFinishFirstBoot`, `Spotlight` active).
  - **600 s UFS native run stats**: **143,222 reads, 0 errors, 586,637,312 bytes (~559.5 MB)** in **11.31 s** (~52 MB/s, 1 slot), clean handoff back to UEFI's transfer list.
  - **Opt-in `ufs_data=1` verified**: `/dev/ufs_ios_data` (`sda13`, 16.0 GiB) mounts cleanly at `/private/var` (`return 0`), alongside `/` (`ios_sys`) and `/redwood` (`root-oslog.apfs`); `ufshc_write()` + `hc_refusal()` whitelist `WRITE(10/16)` strictly within `ios_data` LBA range (`10307578..14501882`).
- **Buttons (`citrus_buttons=1`)**:
  - **Power** (`KPDPWR_N`) and **Volume Down** work via PMIC arbiter (`system 0`, channel `128`).
  - **Volume Up** (`GPIO5` of PM6125, `0xc5`) is left alone because UEFI leaves it `pull-down` and only `system 4` owns channel `46`.
- **SPMI Regulators (verified read-only at report #500)**:
  - `pm6125_l9` (1.8 V): `EN_CTL = 0x80` (ON).
  - `lcdb` (+5.5 V / -5.5 V): `STS1 = 0x80`, `MODULE_RDY = 0x80`, `EN_CTL = 0x80` (ON & READY).
- **Touch (`NT36672A`, `tianma`) — in progress**:
  - Host-download completes cleanly (`110592` bytes, 15 parts, reset state `0xa0`, `FW ver 0x5`, `16 x 36`, `1080 x 2340`).
  - Android MIUI `nvt_ts_resume` matches (`110592` B, 15 parts, `Ver 5`, `PID=5940`, IRQ `281` on `gpio 93`).
  - Verified ruled out: all 3 firmwares (`tianma`, `truly`, `dump-v04`), `gpio_cs` vs `hw_cs`, `400 kHz` vs `8 MHz`, `tx_only=0/1`, `GENI_RX_FIFO` drain, `sleep_ms(50)` vs `sleep_us(400)`, `nvt_auto_recover=1` (runtime re-download fails `0xa0`, default `0` kept), and `before pins` TLMM dump (UEFI leaves SPI pins unconfigured and `gpio 103` reset high). All tests return `00 ff ff ff ff ff ff ff ff 0e 0a 00 01 01 01 00` (`int=hi`).

| Works | Does not work (yet) |
|---|---|
| Lock screen, swipe to unlock, home screen with all icons (two pages), stock iOS 16 wallpapers | Cellular, Bluetooth |
| System gestures: swipe up (home, app switcher), edge swipe (back), Control Center | Charging under our kernel (the phone only discharges) |
| Apps: Settings, Clock, Calendar, Photos, Notes, Safari and more; widgets (Weather, Calendar) on the phone | Metal for apps (in progress: 293 of 456 system shaders already run on the Adreno, see `docs/air.md` in hackios-xnu-userland) |
| Phone touchscreen (FocalTech FT8719/FT8720M on `citrus`, Goodix GT9916 on `redwood`), multitouch, wake on touch; real power and volume keys | App Store content and Apple ID sign-in (no Secure Enclave; FairPlay daemon exits) |
| Up to 8 CPU cores (`cpus=8`; `bootcpu=1 cpus=3` for `citrus` silver cluster), ~20 s to the lock screen | Video and Live Photo recording |
| Adreno GPU through Mesa/freedreno (Adreno 610 on `citrus`, Adreno 642L on `redwood`, `gpu=1`) | |
| Wi-Fi: WCN3980 (`ath10k` port in progress in `wifi/lx/`, `WIFI_ATH10K=1` on `citrus`) / WCN6750 (`ath11k` on `redwood`) | |
| Sound (speakers, main microphone), camera in Camera.app (front/rear, preview, focus, HEIC photos) | |
| Data that iOS writes survives a reboot (`var_store=1 ufs_write=1`); iOS root volume on the phone's flash | |
| Sileo + Procursus (dpkg, apt), tweaks, SSH | |

It is a research bench, not a ROM: a session lasts a given number of seconds, then the kernel returns to the
loader and hands over its log.

## Quick start: QEMU, no kernel build

`prebuilt/` holds the kernel, loader and our programs built from these repositories, so all you need is the system
image, which is made on your machine from Apple's IPSW.

Needs: Linux x86-64, ~12 GB free disk, 4 GB free RAM. Packages (Arch):

```sh
sudo pacman -S --needed git python 7zip lz4 gcc qemu-system-aarch64 qemu-ui-gtk edk2-aarch64
```

(Debian/Ubuntu: `git python3 7zip liblz4-dev gcc qemu-system-arm qemu-efi-aarch64`; 7-Zip must be 23 or newer — it
reads APFS.)

```sh
git clone https://github.com/oosexgang/hackios-xnu-kernel.git hackios
cd hackios
common/setup.sh               # brings hackios-xnu-userland into the same tree, checks the host
ios165/fetch.sh               # downloads 7.4 GB from Apple's CDN and extracts what is needed (5-15 min)
common/build.sh qemu-virt     # builds the APFS images (and the kernel, if the toolchain is there)
common/run.sh qemu-virt       # a 20-minute session in a QEMU window
```

The lock screen appears after 2–3 minutes.

- **Mouse with the left button held = finger.** Unlock / leave an app: swipe up from the very bottom edge; back:
  swipe from the left edge.
- Keys: `H` home, `L` lock/power, `↑`/`↓` volume, `F11` (hold) five fingers.
- From a script: `qemu/touch.py swipe 0.5 0.985 0.5 0.3 250`, `qemu/touch.py tap 0.615 0.71`,
  `qemu/touch.py key home`; screenshot: `qemu/screendump.sh shot.png`.
- Right after SpringBoard appears the system is still registering apps: give it 30–40 s.
- Debian/Ubuntu UEFI firmware: `QEMU_EFI=/usr/share/AAVMF/AAVMF_CODE.fd QEMU_VARS=/usr/share/AAVMF/AAVMF_VARS.fd`.

## On the phone (POCO M3 / citrus)

You need a **POCO M3 (citrus)** with an unlocked bootloader, `adb` and `fastboot`, `citrus.dtb`, a **Mu-Silicium `citrusPkg`** UEFI (`SILICIUM_UEFI.fd`), and the images from the
section above. Nothing is written to the phone's storage.

**The phone's own firmware** is not in the repository and cannot be: it is the vendor's and is taken from the very
phone it will run on, from its Android (or extracted from a POCO M3 firmware/fastboot package):

```sh
adb pull /vendor/firmware/a610_zap.{mdt,b00,b01,b02,elf} fw-gpu/                           # GPU (Adreno 610)
adb pull /vendor/firmware_mnt/image/wlanmdsp.mbn fw-wifi/                                  # Wi-Fi (WCN3980)
adb pull /vendor/firmware_mnt/image/bdwlan.* fw-wifi/                                      # Wi-Fi board data
adb pull /vendor/firmware_mnt/image/adsp.{mdt,b00,...,b32} fw-audio/                       # sound (ADSP)
```

(Put the `fw-*` directories next to the workspace. Wi-Fi also needs `fw-wifi/mac` — the radio's address on one
line — and `fw-wifi/network` — network name and password. `userland/build.sh` prints which firmware went in.)

```sh
common/build.sh citrus                    # images + out/citrus-boot.img
XL_DEVICE=citrus common/run.sh citrus 900 # loader into RAM, system image into RAM, a 15-minute session
```

or step by step with `xl`:

```sh
XL_DEVICE=citrus ./xl enter               # Android -> fastboot -> our loader in RAM (fastboot boot); it brings up its own USB link
XL_DEVICE=citrus ./xl ramdisk             # upload the system image into the phone's RAM, once per loader session
XL_DEVICE=citrus XL_SECS=900 XL_CMDLINE="ufs=2 root_apfs=ufs_userdata bootcpu=1 cpus=1" ./xl run
XL_DEVICE=citrus ./xl screenshot shot.png
XL_DEVICE=citrus ./xl reboot              # back to Android
```

`./xl` with no arguments lists every command (logs, screen and sound recording, camera frames, stop, state...).

## Prebuilt boot image

For **POCO M3 (`citrus`)**, run the **Build Mu-Silicium UEFI (`citrusPkg`)** GitHub Actions workflow (`.github/workflows/build-uefi-citrus.yml`) and download the `silicium-uefi-citrus` artifact to get `out/citrus-boot.img` (the `citrusPkg` UEFI with our loader inside, ready for `fastboot boot`). Upstream releases also attach `hackios-redwood-boot.img` for `redwood`. Neither contains any Apple files; the system image is still made on your machine (above).

## Building from source

`common/build.sh <device>` runs every step that this machine can run and uses `prebuilt/` for the rest.

- **Kernel** — needs [theos](https://theos.dev/docs/installation-linux) in `~/theos` (cctools and
  `iPhoneOS16.5.sdk`) and `clang lld python perl`. Details: [xnu/README.md](xnu/README.md).
  ```sh
  xnu/apply.sh && xnu-deps/setup.sh && ./xnu-build.sh -j8 -k
  ```
- **Loader** — `xnuloader/build.sh` (clang + lld-link, an EFI application without EDK2).
- **Images** — `REST=1 userland/build.sh` (variables documented at the top of that file).
- **UEFI** — [uefi/README.md](uefi/README.md) (Project Silicium port); not needed to run, `prebuilt/uefi` has it.
- After rebuilding: `tools/update-prebuilt.sh` refreshes `prebuilt/`.

## Porting to another device

```sh
common/new-device.sh <codename> path/to/device.dtb   # profile + loader platform from the phone's device tree
```

Then follow [docs/PORTING.md](docs/PORTING.md): the UEFI port, the loader's platform description, the kernel's
drivers, the firmware. Device profiles live in `common/devices/` (`citrus.conf`, `redwood.conf`, `qemu-virt.conf`, `_template.conf`).

## How it works

```
fastboot boot ──► UEFI (Mu-Silicium) ──► xnuloader (EFI application)
                                           │  stays resident: USB link (fastboot protocol),
                                           │  watchdog, receives the kernel's log
                                           ▼
            XNU (BCM2837 config as the base + our platform)
              ├─ GICv3, timer, video console, return to the loader
              ├─ APFS (images in RAM, iOS volume on flash), ramfs (/private/var, /tmp)
              ├─ minicrypto instead of corecrypto, AMFI and Sandbox stand-ins (MAC policies)
              ├─ driver replacements: IOSurface, IOMobileFramebuffer, AppleKeyStore, network stack
              ├─ input: /dev/redwood-touch ◄─ FocalTech FT8719/FT8720M + PM6125 keys (citrus) / Goodix GT9916 (redwood) / virtio-input (QEMU)
              ├─ GPU: Adreno 610 (citrus) / Adreno 642L (redwood), Wi-Fi: WCN3980 (ath10k WIP) / WCN6750 (ath11k), sound: ADSP / virtio-sound
              ▼
   iOS 16.5 launchd → logd, notifyd, cfprefsd, runningboardd, backboardd, SpringBoard, apps
              ├─ our libraries are injected into backboardd, SpringBoard and mediaserverd
              │  (virtual HID services, a few ObjC method swaps — in memory only)
              └─ mediaserverd gets our CoreAudio output device (RedwoodAudio.driver)
```

The iOS programs, frameworks and dyld shared cache are not changed by a single byte: what they miss is done by the
kernel (driver replacements) or by a library the kernel injects with `DYLD_INSERT_LIBRARIES` (`kern.exec_inject`).

## Layout

| Path | What |
|---|---|
| `common/` | `setup.sh` (workspace), `build.sh` / `run.sh` (per device), `new-device.sh`, `devices/*.conf`, `ugit` |
| `xl` | drives the phone over USB: loader, kernel runs, logs, screenshots, screen and sound recording |
| `xnuloader/` | the loader: `loader.c` (UEFI application), `mkpayload.py` (kernel + images + arguments container) |
| `xnu/` | our XNU changes: patch, new files, `apply.sh` / `export.sh` |
| `xnu-deps/` | everything for building XNU on Linux: `setup.sh`, tool wrappers, stubs |
| `xnu-build.sh`, `xnu-env.sh` | kernel build |
| `uefi/`, `mkxnuimg.py` | the UEFI port and packing the boot image for `fastboot boot` |
| `wifi/lx/` | the layer on which Linux's Wi-Fi driver builds for our kernel |
| `qemu/` | QEMU runs, touch input, screenshots, stack symbolication |
| `tools/` | recording (`recording.py`, `sound.py`), UFS/flash tools, `mk-ath10k.sh`, `mk-ath11k.sh`, `new-workspace.sh`, host tests |
| `prebuilt/` | built kernel, loader and UEFI pieces (`NOTICES.md` for the third-party code in the kernel) |
| `docs/` | screenshots, [checks.md](docs/checks.md), [PORTING.md](docs/PORTING.md) |

## Debugging

- Session log: QEMU's stdout or `logs/HHMMSS-run.log` from the phone.
- `RC_JOBS=rc.jobs.tour REST=1 userland/build.sh` — an image that unlocks and opens every app of the first page.
- `userabort:` in the log is the stack of a process that called `abort()`; `usertrap:` (with `systrace=1`) — crashes.
- Live stacks (QEMU): `qemu/touch.py stacks NAME`, then `qemu/symstack.py LOG NAME`
  (needs [`ipsw`](https://github.com/blacktop/ipsw)).
- How a check can lie to you: [docs/checks.md](docs/checks.md).

## Screenshots

From the phone's screen, one session (`GL=1 REST=1`, `gpu=1`):

<p>
<img src="docs/homescreen-2.jpg" width="160" alt="Home screen, page 2">
<img src="docs/search.jpg" width="160" alt="Search">
<img src="docs/settings-general.jpg" width="160" alt="Settings > General">
<img src="docs/calendar.jpg" width="160" alt="Calendar">
<img src="docs/clock.jpg" width="160" alt="Clock">
</p>
<p>
<img src="docs/wallet.jpg" width="160" alt="Wallet">
<img src="docs/messages.jpg" width="160" alt="Messages">
<img src="docs/music.jpg" width="160" alt="Music">
<img src="docs/maps.jpg" width="160" alt="Maps">
<img src="docs/appstore-tabs.png" width="160" alt="App Store">
</p>

## Licenses

- No iOS files are in the repositories: `ios165/fetch.sh` downloads them from Apple's CDN to your machine.
- `xnu/` is a derivative work of XNU and is distributed under APSL 2.0, like XNU itself; `prebuilt/mach.*` is the
  kernel built from it. It also contains ath11k (BSD-3-Clause-Clear) and FreeBSD LinuxKPI code (BSD-2-Clause):
  see [prebuilt/NOTICES.md](prebuilt/NOTICES.md).
- `xnu/files/bsd/miscfs/apfs/libzbitmap/` and `xnu-deps/build/lzbitmap/` — libzbitmap (Corellium LLC, MIT here);
  `xnu/files/bsd/miscfs/apfs/libdeflate/` — libdeflate 1.24 (Eric Biggers, MIT, `COPYING` there).
- ath11k, Linux and FreeBSD sources are not in the repository: `tools/mk-ath11k.sh` fetches pinned releases.
  `wifi/lx/patches/*.patch` are our changes to FreeBSD headers; the rest of `wifi/lx/` is ours.
- `uefi/files/Binaries/redwood` and `prebuilt/uefi/SILICIUM_UEFI.fd` contain UEFI drivers from the phone's
  Xiaomi firmware, distributed the way Project Silicium distributes them for other devices;
  `prebuilt/uefi/mkbootimg.py` — AOSP, Apache-2.0.
- This repository is licensed under the [Apple Public Source License 2.0](LICENSE): our changes to XNU are a derivative of XNU and must be, and our other code here (loader, scripts) is released under the same license. Third-party code keeps its own license, as listed above.

## Team

OOSEX GANG — [@oodze](https://t.me/oodze) (founder), [@netusd](https://t.me/netusd), [@wannqn](https://t.me/wannqn),
[@hxfuxyyXD](https://t.me/hxfuxyyXD). News: [t.me/oosexgangdevs](https://t.me/oosexgangdevs).
