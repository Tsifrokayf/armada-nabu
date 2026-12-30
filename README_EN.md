# Armada OS for Xiaomi Pad 5 (`nabu`)

**[English](README_EN.md) | [Русский](README.md)**

A port of **[Armada OS](https://github.com/armada-os/armada)** (SteamOS-like ARM64 Linux: **Gamescope + Steam Game Mode + FEX-Emu + Proton ARM64 + Mesa Turnip + KDE Plasma**) for **Xiaomi Pad 5 (`nabu`, Snapdragon 860 / SM8150-AC, Adreno 640, 6 GB RAM, 128/256 GB UFS 3.1)** with **Dual-Boot / Triple-Boot support for any Android ROM (MIUI 12.5–14, HyperOS 1–3, LineageOS, crDroid, PixelOS, AOSP)**, **Single-Boot (100% disk)**, interactive partition size selection in GB, deep hardware optimization, and ready-to-run cross-platform installers.

> **[Full Step-by-Step Installation Guide (Windows / macOS / Linux) → INSTALL_EN.md](INSTALL_EN.md)**  
> **[Download Ready-to-Flash Release & Installers → GitHub Releases](https://github.com/Tsifrokayf/armada-nabu/releases/latest)**  
> **[Universal ARM64 Hardware Optimization Kit (for porting to other devices) → Tsifrokayf/armada-arm64-opt](https://github.com/Tsifrokayf/armada-arm64-opt)**

---

## What Was Built to Make the Port Work

1. **Mainline Linux 7.4 Kernel + Unified Kernel Image (`7.4.0-armada-nabu+`)**:
   - Based on [Kumar-Jy/linux](https://github.com/Kumar-Jy/linux) (`nabu/7.4.y`) with full Xiaomi Pad 5 hardware bring-up: 2.5K 120 Hz NT36523 panel, touchscreen + Xiaomi Smart Pen stylus, Adreno 640 + Mesa Turnip Vulkan 1.3, quad CS35L41 speakers with PipeWire DSP protection, WCN3990 Wi-Fi/Bluetooth, Qualcomm Iris hardware video decoder, SLPI sensors, and `s2idle` deep sleep.
   - Kernel config expanded for Armada/Steam/FEX: `SCHED_CLASS_EXT` + `DEBUG_INFO_BTF`, `USERFAULTFD`, `SECCOMP_FILTER`, `BINFMT_MISC`, `UHID`/`UINPUT`, full gamepad driver suite (Steam, DualSense/DS4, Xbox `xpad`, Nintendo Switch, Logitech), ZRAM `zstd` (`5.3 GB`) + MGLRU, USB-C Ethernet gadget, `exfat`/`ntfs3`, and `/proc/config.gz`.
   - Automated **UKI** generation (`armada-nabu.efi` = `vmlinuz` + `dracut` initramfs with early firmware + `sm8150-xiaomi-nabu.dtb` + `cmdline`) and clean Armada profile integration (`device-env`, `xiaomi-nabu.conf`, `device-quirks`, masking conflicting handheld/bootc-only units).
2. **2.5K 120 Hz Display, Touchscreen & Auto-Rotation**:
   - Native landscape `2560×1600 @ 60/120 Hz` (`--force-orientation right --custom-refresh-rates 60,120 --fake-output-mm 236x148`) in Steam Game Mode.
   - Dynamic **`nabu-touch-matrix`** hook: applies the SPI touch rotation matrix (`0 1 0 -1 0 1`) during Gamescope sessions and automatically removes it when switching to **KDE Plasma Desktop**, enabling full 4-way accelerometer auto-rotation and stylus support.
   - Fixed Qualcomm SSC sensor stack (`hexagonrpcd-sdsp` with `10-nabu-slpi.conf` drop-in + `libssc-0.4.4-3` + `iio-sensor-proxy-3.9-7` + `nabu-autobrightness`): accelerometer, ambient light sensor, and proximity sensor active out of the box.
3. **Hardware & Upstream Linux Bug Fixes**:
   - **PMIC RTC (`/dev/rtc0`) & `qcom-fg` Fuel Gauge (`0005`)**: fixed an upstream Linux 7.4 bug in `drivers/nvmem/qcom-spmi-sdam.c` where `sdam_config.size = 128` rejected valid SDAM register offsets `0x80..0xBF` with `-ERANGE` (`-34`). Exposing the full `231`-byte register range restores `/dev/rtc0` (`rtc-pm8xxx`, accurate time preserved across cold boots without network) and `qcom-fg` learned capacity/cycle persistence.
   - **Qualcomm Iris Hardware Video Decode (V4L2 / VA-API)**: added `/dev/video-dec0` & `/dev/video-enc0` udev symlinks (`60-media.rules`) and `LIBVA_DRIVER_NAME=msm`, enabling hardware H.264/HEVC/VP9 decode with zero `video-dec0` errors in Steam/browsers.
   - **Fixed Weak Wi-Fi (`+12 dBm` / `23 dBm` TX) & Outdated Bluetooth Firmware (`armada-nabu-wifi-bdf`)**: automatically extracts Xiaomi Pad 5 K82 factory Wi-Fi RF calibration (`bd_k82g.bin` → `board-2.bin`, up to `866.7 MBit/s` and `1.2 ms` ping) from `modem_a/b` and factory 2024 Bluetooth firmware (`crbtfw32.tlv` `BTFM.CHE.3.2.1-00244` + calibrated `crnv32.bin`, replacing 2019 stock firmware) from `bluetooth_a/b`.
   - **Fixed cgroups `fork()` Rejections Under Steam/Proton (`TasksMax=infinity`)**: lifted PID limits for `user-.slice` and `gamescope-session-plus@`.
4. **Universal Multi-Boot with Any Android ROM (`rEFInd + DBKP`) & Interactive Partition Sizing**:
   - **Compatible with ANY Android ROM for `nabu`**: MIUI 12.5 / 13 / 14, HyperOS 1 / 2 / 3, LineageOS, crDroid, PixelOS, Evolution X, ArrowOS, Paranoid Android (stock & custom kernels). Auto-detects the active A/B slot (`_a` / `_b`), preserves `vendor_boot` and `userdata`, and works both from rooted Android (Magisk/KernelSU/APatch) AND **without Android root** directly from TWRP / OrangeFox.
   - **Built-in interactive partition wizard (`--partition`)**: choose exact sizes in GB on 128 GB and 256 GB tablets for **Dual-Boot** (Android + Armada OS), **Triple-Boot** (Android + Windows + Armada OS, preserving `EFI/Microsoft`), or **Single-Boot** (100% disk for Armada OS).
   - Touch-friendly landscape **rEFInd** boot menu (`Armada OS` / `Android` / optional `Windows`), automatic `linux` filesystem expansion (`x-systemd.growfs`), Android-sparse rootfs image for cross-platform `fastboot`, and USB-C Ethernet + SSH (`armada@fe80::50:f2ff:fe00:2`).

---

## Performance & Hardware Optimizations (Baked In)

1. **NabuSuper Edition Kernel — GPU/DDR Overclock, Debloat & 33W Fast Charging**:
   - **Debloat & Kryo 485 (`-mcpu=cortex-a76`) build**: stripped heavy runtime tracing/debug overhead (`FTRACE`, `FUNCTION_TRACER`, `IRQSOFF_TRACER`, `SCHED_TRACER`, `STACK_TRACER`, `SLUB_DEBUG`, `DYNAMIC_DEBUG`, `ATH10K_DEBUG`, `PM_DEBUG`, `audit=0`) and absent hardware (`WWAN`, `MHI`, `RC_CORE`, `MTD`, `DVB`). Enabled `ARM64_LSE_ATOMICS` and **TCP BBR + `FQ` / `FQ-CoDel`**.
   - **Adreno 640 `692 MHz` OC + `+35%` LPDDR4X Bandwidth (`8.37 GB/s`) + AdrenoBoost (`0002`, `0003`, `0004`)**:
     - Rock-solid **`692 MHz`** (`RPMH_REGULATOR_LEVEL_TURBO`, 0 GPU hangchecks) + `8.37 GB/s` peak GPU DDR interconnect bandwidth (`2092 MHz`).
     - Responsive `AdrenoBoost` devfreq (`polling_ms = 15 ms`, `upthreshold = 35%`, `downdifferential = 15%`, `50 ms` idle hold instead of `1 ms`) and `90°C` GPU passive thermal trip (critical `110°C` untouched).
   - **Updated Adreno 640 SQE Microcode `0x016ee207`**: removed stale uncompressed `a630_sqe.fw` (`0x016ee190`) that shadowed `qcom-firmware`'s newer `a630_sqe.fw.xz` (`0x016ee207`) + `a640_gmu.bin.xz` (`GMU v2.0.261`).
   - **Up to 33W Fast Charging**: **LN8000 2:1** charge pump + **USB-PD 9V/3A & PPS 5–12V/3A** dynamically steered by **`armada-nabu-ppsd`** (`2 × Vbat + 0.35 V` with thermal & CV tapering), plus patch **`0001`** (PMIC FCC raised from `1.95 A` → **`3.0 A`**, USB-PD APSD fallback cut from `15 s` → **`3 s`**).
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

## Building from Source

```bash
# Build rootfs + UKI + rEFInd/DBKP with streaming <=1900 MiB zstd release parts:
OUTPUT_FORMAT=zst-parts ./scripts/build-rootfs-local.sh ./output

# Or build a single Android-sparse armada-nabu-rootfs.img:
./scripts/build-rootfs-local.sh ./output
```

---

## Credits

- [armada-os/armada](https://github.com/armada-os/armada) — Base Armada OS image
- [Kumar-Jy/linux](https://github.com/Kumar-Jy/linux), [Kumar-Jy/nabu-pkgs](https://github.com/Kumar-Jy/nabu-pkgs), [Kumar-Jy/xiaomi-nabu-fedora](https://github.com/Kumar-Jy/xiaomi-nabu-fedora), [Kumar-Jy/twrp_device_xiaomi_nabu](https://github.com/Kumar-Jy/twrp_device_xiaomi_nabu) — Linux 7.4 drivers, packages, and Hybrid TWRP for Xiaomi Pad 5
- [mengguizzz/armada-pipa](https://github.com/mengguizzz/armada-pipa) and [code002-2/Armadaos](https://github.com/code002-2/Armadaos) — Armada OS tablet porting reference
