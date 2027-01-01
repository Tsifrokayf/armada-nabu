# Armada OS for Xiaomi Pad 5 (`nabu`)

**[English](README_EN.md) | [Русский](README.md)**

A port of **[Armada OS](https://github.com/armada-os/armada)** (SteamOS-like ARM64 Linux: **Gamescope + Steam Game Mode + FEX-Emu + Proton ARM64 + Mesa Turnip + KDE Plasma**) for **Xiaomi Pad 5 (`nabu`, Snapdragon 860 / SM8150-AC, Adreno 640, 6 GB RAM, 128/256 GB UFS 3.1)** with **Dual-Boot / Triple-Boot support for any Android ROM (MIUI 12.5–14, HyperOS 1–3, LineageOS, crDroid, PixelOS, AOSP)**, **Single-Boot (100% disk)**, interactive partition size selection in GB, deep hardware optimization, and ready-to-run cross-platform installers.

> **[Full Step-by-Step Installation Guide (Windows / macOS / Linux) → INSTALL_EN.md](INSTALL_EN.md)**  
> **[Download Ready-to-Flash Release & Installers → GitHub Releases](https://github.com/Tsifrokayf/armada-nabu/releases/latest)**  
> **[Universal ARM64 Hardware Optimization Kit (for porting to other devices) → Tsifrokayf/armada-arm64-opt](https://github.com/Tsifrokayf/armada-arm64-opt)**

---

## What Was Built to Make the Port Work

1. **Mainline Linux 7.4 Kernel + Unified Kernel Image (`7.4.0-armada-nabu`)**:
   - Based on [Kumar-Jy/linux](https://github.com/Kumar-Jy/linux) (`nabu/7.4.y`) with full Xiaomi Pad 5 hardware bring-up: 2.5K 120 Hz NT36523 panel, touchscreen + Xiaomi Smart Pen stylus, Adreno 640 + Mesa Turnip Vulkan 1.3, quad CS35L41 speakers with PipeWire DSP protection, WCN3990 Wi-Fi/Bluetooth, Qualcomm Iris hardware video decoder, SLPI sensors, front camera `ov8856`, and `s2idle` deep sleep.
   - Kernel config expanded for Armada/Steam/FEX and Android app support (Lepton): `SCHED_CLASS_EXT` + `DEBUG_INFO_BTF`, `USERFAULTFD`, `SECCOMP_FILTER`, `BINFMT_MISC`, `ANDROID_BINDER_IPC_RUST`, `EROFS_FS`, `NABU_VIRTUAL_ALS`, `UHID`/`UINPUT`, full gamepad driver suite (Steam, DualSense/DS4, Xbox `xpad`, Nintendo Switch, Logitech), ZRAM `zstd` (`5.3 GB`) + MGLRU, USB-C Ethernet gadget, `exfat`/`ntfs3`, and `/proc/config.gz`.
   - Automated **UKI** generation (`armada-nabu.efi` = `vmlinuz` + `dracut` initramfs with early firmware + `sm8150-xiaomi-nabu.dtb` + `cmdline`) and clean Armada profile integration (`device-env`, `xiaomi-nabu.conf`, `device-quirks`, masking conflicting handheld/bootc-only units).
2. **2.5K 120 Hz Display, Touchscreen, Dual-Sensor Adaptive Brightness & Auto-Rotation**:
   - Native landscape `2560×1600 @ 60/120 Hz` (`--force-orientation right --custom-refresh-rates 60,120 --fake-output-mm 236x148`) in Steam Game Mode.
   - Dynamic **`nabu-touch-matrix`** hook: applies the SPI touch rotation matrix (`0 1 0 -1 0 1`) during Gamescope sessions and automatically removes it when switching to **KDE Plasma Desktop**, enabling full 4-way accelerometer auto-rotation and stylus support.
   - **Real-Time Dual-Sensor Adaptive Brightness (`nabu-als-bridge` + patch `0006`)**: Xiaomi Pad 5's stock ALS sits on the back next to the flash and flickers whenever a hand or case covers it. `nabu-als-bridge` samples the front selfie camera (`ov8856`, minimal resolution; patch `0007` silences `dmesg` spam) as the stable primary light sensor fused with the rear ALS into a virtual IIO sensor wired directly into SteamOS's native **Adaptive Brightness** toggle (`STEAM_ENABLE_DYNAMIC_BACKLIGHT=1`).
   - Fixed Qualcomm SSC sensor stack (`hexagonrpcd-sdsp` with boot-race-safe `10-nabu-slpi.conf` drop-in + `libssc-0.4.4-3` + `iio-sensor-proxy-3.9-7` + `nabu-autobrightness`).
3. **Built-In Decky Plugins (Auto RU / EN Language) & Full MangoHud Telemetry**:
   - **On-Screen Gamepad v4.2 (`Armada Touch Controls`)**: zero-FPS-impact multi-touch controller rendered on Gamescope's `notificationWindow` layer with analytical spring physics, stick guard halos (blocking stray mouse-clicks near sticks), a top-bar Quick-Hide 👁 toggle, and instant 0 ms auto-hide whenever Steam Menu or Decky QAM opens:
     - **Full-Custom Steam Link (Android)-Style Visual Editor**: visual 27-item Control Tray with drag-out placement directly onto the canvas, corner-handle & 2-finger pinch resize, drag-to-trash, per-button Inspector with RGBA color & opacity sliders, custom shape (Auto/Circle/Rect), Hold/Toggle Latch mode, action binding, and `•••` Layout Menu (Copy/Paste layout, Base presets, Clear screen blank).
     - **Steam Deck Controller Preset**: dual capacitive square touchpads (`PAD L` / `PAD R`: mouse + tap-click, camera stick, D-Pad, or scroll wheel) plus `L4/L5/R4/R5` back grip paddles.
     - **Hybrid Mobile Shooter Mode (`Hybrid FPS`)**: floating left thumbstick + full right-half touch-look camera surface (**Right Stick** output for all gamepad games or **Raw 1:1 Mouse** for PC FPS).
     - **Genre Auto-Detection & Full Per-Game Profiles**: save custom layouts, opacity, scale, aim mode/sensitivity, and trackpad modes per Steam `AppID`, with instant auto-hide when any BT/USB gamepad connects.
     - **Online Community Layouts Hub (Steam Input style)**: browse and 1-tap download configs grouped by game with **author Steam nickname**, plus 1-tap publishing and `ARMADA1:...` share codes.
   - **Power & Thermals (`Nabu Power` + `nabu-bypass` CLI)**: PM8150B SMB5 **Hardware Bypass Charging** (powers the tablet directly from USB-C without charging the battery, 21% safety floor), **Auto-Bypass in Games**, **55–100% Charge Limit** (plus native SteamOS `BatteryChargeLimit1` fix via `sm8150.toml`), and **live manual GPU (`65–92°C`) & CPU (`65–95°C`) hardware thermal limits** with 1-tap presets (*Cool / Balanced / Stock / Max*) and live telemetry tiles.
   - **Game Auto-Optimizer v2 (`Armada Auto-Optimizer` + `armada-game-opt` CLI)**: hardware-aware automatic game optimizer wired into Armada OS's native `armada_launch_plugins` hook, a background **newly-installed game watcher** (`StateFlags == 4`), and a bilingual RU/EN Decky QAM panel: inspects installed executables (`PE32`/`PE32+`/`ELF`), discovers **NVIDIA App-style in-game graphics config interaction points** (dedicated adapters for *FlatOut UC* `options.cfg`, *FromSoftware* `GraphicsConfig.xml`, *Factorio* `config.ini`, *Unreal Engine* `GameUserSettings.ini` + universal heuristic `.ini/.cfg/.xml/.json` scanner with automatic `.orig.bak` backups), enforces universal Steam/Gamescope resolution overrides, provides one-tap **per-game optimization** & full **Advanced Manual Settings** (Proton, FEX, CPU cores, Gamescope scaler, `DXVK floatEmulation`/Present Mode/Latency/Threads/Async, LAA, Turnip fix & per-effect toggles), and displays live bottleneck telemetry (*Game GPU vs Gamescope GPU vs Big+Prime CPU*).
   - **Full MangoHud Performance Overlay (`libnabu-mango-shim.so` + `nabu-hud-batt` + `/etc/MangoHud/presets.conf`)**: exposes real-time Adreno 640 frequency (`257–692 MHz`), GPU/CPU load & Prime core temp (`cpu7_bottom_thermal`), battery `%` / `W` / time remaining, and **battery temperature (°C) + live wattage (`USB W` / `BYPASS` / discharge `W`)** across Steam QAM levels `1–4` with all dead desktop `0°C`/`0 RPM`/`0 mV` rows removed.
4. **Hardware, Controller & Networking Bug Fixes**:
   - **PMIC RTC (`/dev/rtc0`) & `qcom-fg` Fuel Gauge (`0005`)**: fixed upstream Linux 7.4 `qcom-spmi-sdam` size cap (`128` → `231` bytes), restoring `/dev/rtc0` and `qcom-fg` learned capacity/cycle persistence.
   - **Qualcomm Iris Hardware Video Decode (V4L2 / VA-API)**: `/dev/video-dec0` & `/dev/video-enc0` udev symlinks (`60-media.rules`) + `LIBVA_DRIVER_NAME=msm`.
   - **DirectInput / Steam Input Fix in Proton (`98-nabu-hide-touchpad-joystick.rules` + `PROTON_DISABLE_HIDRAW`)**: hides the phantom Xiaomi keyboard-cover touchpad joystick (`3206:3ffc`) and stops Wine `winebus.sys` from bypassing Steam Input via `hidraw` — fixing BT and touch controller input in games like *Dark Souls II* and legacy DirectInput titles.
   - **Fixed Weak Wi-Fi (`+12 dBm` / `23 dBm` TX), PMTU & 2024 Bluetooth Firmware (`armada-nabu-wifi-bdf`)**: auto-extracts factory `bd_k82g.bin` → `board-2.bin` (`866.7 MBit/s`) and 2024 Bluetooth firmware (`BTFM.CHE.3.2.1-00244` + `crnv32.bin`) from tablet partitions; enables RFC 4821 `net.ipv4.tcp_mtu_probing=1` to prevent stalled Armada Store / Android app downloads on reduced-MTU networks.
   - **Fixed cgroups `fork()` Rejections Under Steam/Proton (`TasksMax=infinity`)**: lifted PID limits for `user-.slice` and `gamescope-session-plus@`.
5. **Universal Multi-Boot with Any Android ROM (`rEFInd + DBKP`) & Interactive Partition Sizing**:
   - **Compatible with ANY Android ROM for `nabu`**: MIUI 12.5 / 13 / 14, HyperOS 1 / 2 / 3, LineageOS, crDroid, PixelOS, Evolution X, ArrowOS, Paranoid Android (stock & custom kernels). Auto-detects the active A/B slot (`_a` / `_b`), preserves `vendor_boot` and `userdata`, and works both from rooted Android (Magisk/KernelSU/APatch) AND **without Android root** directly from TWRP / OrangeFox.
   - **Built-in interactive partition wizard (`--partition`)**: choose exact sizes in GB on 128 GB and 256 GB tablets for **Dual-Boot** (Android + Armada OS), **Triple-Boot** (Android + Windows + Armada OS, preserving `EFI/Microsoft`), or **Single-Boot** (100% disk for Armada OS).
   - Touch-friendly landscape **rEFInd** boot menu (`Armada OS` / `Android` / optional `Windows`), automatic `linux` filesystem expansion (`x-systemd.growfs`), Android-sparse rootfs image for cross-platform `fastboot`, and USB-C Ethernet + SSH (`armada@fe80::50:f2ff:fe00:2`).

---

## Performance & Hardware Optimizations (Baked In)

1. **NabuSuper Edition Kernel — GPU/DDR Overclock, Debloat & 33W Fast Charging**:
   - **Debloat & Kryo 485 (`-mcpu=cortex-a76`) build**: stripped heavy runtime tracing/debug overhead (`FTRACE`, `FUNCTION_TRACER`, `IRQSOFF_TRACER`, `SCHED_TRACER`, `STACK_TRACER`, `SLUB_DEBUG`, `DYNAMIC_DEBUG`, `ATH10K_DEBUG`, `PM_DEBUG`, `audit=0`) and absent hardware (`WWAN`, `MHI`, `RC_CORE`, `MTD`, `DVB`). Enabled `ARM64_LSE_ATOMICS` and **TCP BBR + `FQ` / `FQ-CoDel`**.
   - **Adreno 640 `692 MHz` OC + `+35%` LPDDR4X Bandwidth (`8.37 GB/s`) + AdrenoBoost (`0002`, `0003`, `0004`)**:
     - Rock-solid **`692 MHz`** (`RPMH_REGULATOR_LEVEL_TURBO`, 0 GPU hangchecks) + `8.37 GB/s` peak GPU DDR interconnect bandwidth (`2092 MHz`).
     - Responsive `AdrenoBoost` devfreq (`polling_ms = 15 ms`, `upthreshold = 35%`, `downdifferential = 15%`, `50 ms` idle hold instead of `1 ms`) and tunable GPU passive thermal trip **`87°C` / hot `90°C`** (critical `110°C` untouched; adjustable live via **Nabu Power** for GPU `65–92°C` and CPU `65–95°C`).
   - **Updated Adreno 640 SQE Microcode `0x016ee207`**: removed stale uncompressed `a630_sqe.fw` (`0x016ee190`) that shadowed `qcom-firmware`'s newer `a630_sqe.fw.xz` (`0x016ee207`) + `a640_gmu.bin.xz` (`GMU v2.0.261`).
   - **Up to 33W Fast Charging + Hardware Bypass**: **LN8000 2:1** charge pump + **USB-PD 9V/3A & PPS 5–12V/3A** dynamically steered by **`armada-nabu-ppsd`** (`2 × Vbat + 0.35 V`, thermal & CV tapering, tested across Xiaomi 90W, OnePlus 100W USB-A, and USB-C PD powerbanks), patch **`0001`** (`3.0 A` PMIC FCC, `2.5 s` USB-PD APSD fallback), plus **Hardware Bypass Charging** via **Nabu Power** / `nabu-bypass`.
2. **Fixed 5.4× Adreno 640 GPU Slowdown in Proton 11 ARM64 / Turnip**:
   - Disabled Steam Frame (Adreno 750) default **`tu_override_uncached_as_cache_coherent=false`** in `/etc/armada/game-tweaks.json` & `/etc/environment.d/90-armada-nabu-turnip.conf`: on SM8150's non-coherent SMMU it caused CPU cache-snoop storms and a **5.4× FPS drop** (`4.2 → 22.8 FPS` in *FlatOut Ultimate Carnage CE* at `1440×900` Ultra). Disabled incompatible VR layers (`VK_LAYER_VALVE_rpo`, `VK_LAYER_VALVE_fdm_injection`).
3. **2.6×–4.2× Faster Rotated Gamescope Compositor (`libVkLayer_armada_nabu_gs_opt.so` + `90-armada-nabu.lua`)**:
   - Because Adreno 640 lacks `supports_uav_ubwc`, stock Gamescope rotated 90° (`1600×2560 LINEAR`) consumed `11.33–15.4 ms/frame` (up to `67%` GPU at 60 FPS).
   - Dedicated 16 KB `spirv-val`-verified Vulkan layer (active exclusively for `/usr/bin/gamescope`) rewrites **`cs_composite_blit` (`Linear`)** and **`cs_composite_rcas_16x16` (`FSR` / `SGSR`)** to transposed **`LocalSize(32,4,1)`** (full 128-byte cache-line coalescing) and hardware bilinear `textureLod` on SDR while **preserving exact hardware `sRGB ↔ linear` color accuracy, `FsrRcasF` sharpening, and automatic HDR (`c_output_eotf != 0`)**:
     - **`Linear`**: `11.33 ms` → **`2.68 ms/frame`** (**`4.2×` faster**, game GPU share jumped from `74.3%` to **`92.2%`**);
     - **`AMD FSR 1.0`**: `~15.4 ms` → **`5.59 ms/frame`** (**`2.7×` faster**);
     - **`Qualcomm SGSR`**: `~15.4 ms` → **`5.82 ms/frame`** (**`2.6×` faster**).
4. **FEX-Emu `Multiblock=1` (+29–47% x86/x64 CPU Speedup)**:
   - Enabled cross-block JIT (`"Multiblock": "1"`) in `/usr/share/fex-emu/Config.json`. Live Snapdragon 860 A/B benchmark measured **`+47%`** speedup idle (`4367 → 2965 ms`) and **`+29%`** under active 3D game load (`4314 → 3338 ms`).
5. **Strict Big+Prime Core Isolation & Dynamic Prime Steering (`armada-nabu-isolator`)**:
   - **Games strictly on Big+Prime cores (`4–7`, `2.42 / 2.96 GHz`)**: zero game threads ever touch slow Cortex-A55 `0–3`; enables `WINE_CPU_TOPOLOGY`, `EEVDF`, `nice=-10`, and `ionice BE 0`.
   - **Dynamic Prime-core steering**: samples thread CPU ticks every 2s and pins the single hottest game thread (`game.exe` or `dxvk-cs`) to **Prime core `7` (`2.96 GHz`)** (exclusive mode at `≥60%` load, moving sibling threads to `4–6`).
   - **Full OS & UI offload to LITTLE (`0–3`, `1.79 GHz`)**: hardware IRQs, unbound workqueues (`cpumask=0f`), `system.slice`, `pipewire`/`wireplumber`, plus `gamescope-wl`, `Xwayland`, `steam`, and all `steamwebhelper` processes during gameplay.
   - **Active hardware boost + 15-second debounce**: raises CPU/GPU/UFS 3.1 (`300 MHz`, `clkgate=0`, `auto_hibern8=0`) floors and softly reclaims `system.slice` into ZSTD ZRAM on game launch; waits 15 seconds on exit before dropping to idle. Removed CPU throttling from the `balanced` profile (`schedutil` up to full `1.79 / 2.42 / 2.96 GHz`).
6. **Ultra-Low-Latency Bluetooth Gamepads (92 Hz / `10–11 ms` ACL, `3–6 ms` to Steam UI)**:
   - Disabled L2CAP ERTM (`disable_ertm=1`), moved Classic BR/EDR HID into kernel `hidp.ko` (`UserspaceHID=false`), enabled direct `/dev/hidraw*` access (`uaccess`), BLE `7.5 ms` interval, and locked `bluetooth` & `inputplumber` in physical RAM (`MemorySwapMax=0`, `Nice=-10`).
   - On any BT HID connect, `armada-nabu-isolator` automatically disables HCI Sniff/Hold, negotiates **`HCI_QoS_Setup` down to WCN3990's `2.5 ms` hardware floor** (halving ACL poll interval from `21–25 ms` to **`10–11 ms`**, `0` spikes `>20 ms`), sets **`Automatic Flush Timeout = 10 ms`**, keeps BT UART awake (`power/control=on`) with **IRQ 164 pinned to `CPU 3`**, clears **`EV_ABS fuzz=0` & `flat=0`** across all 6 analog axes, and extends Qualcomm IBS sleep to `60 s`.
7. **6 GB RAM, UFS 3.1 & QDSP6 / Bluetooth Hi-Res Audio**:
   - **Memory**: `5.3 GB` ZRAM `zstd` (`~5.5×` compression), `THP=madvise`, `defrag=defer+madvise`, `MGLRU min_ttl_ms=1000`, `vfs_cache_pressure=50`, `compaction_proactiveness=0`, `sched_autogroup_enabled=0`.
   - **UFS 3.1**: `scheduler=none`, `rq_affinity=2`, `read_ahead_kb=256`.
   - **Audio**: PipeWire aligned to QDSP6's 480-frame (`10 ms`) hardware DMA period (`quantum=480`, `min=240`, `max=1920`, `power-of-two=false`, `44.1–192 kHz` — **`0` xruns** under game load) + WirePlumber **LDAC HQ (990 kbps) / LC3 / SBC-XQ / AAC** with hardware volume.

---

## Quick Install (Dual-Boot / Triple-Boot / Single-Boot)

See **[INSTALL_EN.md](INSTALL_EN.md)** for full instructions including interactive GB partition sizing, first boot setup, and rollback.

- **Windows 10/11:** download all files from [Releases](https://github.com/Tsifrokayf/armada-nabu/releases/latest) into one folder and run **`flash-dualboot.bat`**:
  - `[2]` — interactive partition wizard in TWRP/OrangeFox (choose exact GB size);
  - `[1]` — install Dual-Boot / Triple-Boot alongside any Android ROM;
  - `[3]` — install Single-Boot (100% disk Armada OS only);
  - `[4]` — update UKI kernel only (`armada-nabu.efi`, keeps Steam games);
  - `[6]` — restore clean Android from backup.
- **macOS / Linux:**
  ```bash
  chmod +x flash-dualboot.sh
  ./flash-dualboot.sh --partition          # (optional: choose exact GB size in TWRP/OrangeFox)
  ./flash-dualboot.sh .                    # Dual-Boot / Triple-Boot alongside any Android ROM
  ./flash-dualboot.sh --single-boot .      # Single-Boot (100% disk Armada OS only)
  ./flash-dualboot.sh --update-kernel      # Kernel-only update (keeps Steam games)
  ./flash-dualboot.sh --restore ~/Downloads/nabu_armada_backup
  ```

---

## Upgrading an Existing Armada OS Install (In-Place, Keeps All Games & Data)

Already running an older Armada OS build on your Xiaomi Pad 5? **No reinstall needed** — the in-place updater upgrades the Linux 7.4 kernel, regenerates the UKI (with automatic backup), syncs all Decky plugins (*Armada Touch Controls*, *Nabu Power*, & *Armada Auto-Optimizer*), installs the MangoHud overlay bridge, dual-sensor adaptive brightness, and all configs in one command (run in Konsole or over SSH):

```bash
# Online upgrade from GitHub (works even on older builds without armada-nabu-update):
curl -fsSL https://raw.githubusercontent.com/Tsifrokayf/armada-nabu/main/scripts/update-armada-nabu.sh | sudo bash

# On newer builds with the built-in command:
sudo armada-nabu-update

# Offline upgrade (after downloading armada-nabu-update.tar.gz from GitHub Releases):
sudo armada-nabu-update /path/to/armada-nabu-update.tar.gz

# Check installed vs latest GitHub Release without making changes:
armada-nabu-update --check
```

---

## Building from Source

```bash
# Build rootfs + UKI + rEFInd/DBKP with streaming <=1900 MiB zstd release parts:
OUTPUT_FORMAT=zst-parts ./scripts/build-rootfs-local.sh ./output

# Build the in-place OTA updater bundle (armada-nabu-update.tar.gz + .sha256):
./scripts/build-update-bundle.sh ./output

# Or build a single Android-sparse armada-nabu-rootfs.img:
./scripts/build-rootfs-local.sh ./output
```

---

## Credits

- [armada-os/armada](https://github.com/armada-os/armada) — Base Armada OS image
- [Kumar-Jy/linux](https://github.com/Kumar-Jy/linux), [Kumar-Jy/nabu-pkgs](https://github.com/Kumar-Jy/nabu-pkgs), [Kumar-Jy/xiaomi-nabu-fedora](https://github.com/Kumar-Jy/xiaomi-nabu-fedora), [Kumar-Jy/twrp_device_xiaomi_nabu](https://github.com/Kumar-Jy/twrp_device_xiaomi_nabu) — Linux 7.4 drivers, packages, and Hybrid TWRP for Xiaomi Pad 5
- [mengguizzz/armada-pipa](https://github.com/mengguizzz/armada-pipa) and [code002-2/Armadaos](https://github.com/code002-2/Armadaos) — Armada OS tablet porting reference
