# Armada OS Installation Guide for Xiaomi Pad 5 (`nabu`)

**[English](INSTALL_EN.md) | [Русский](INSTALL_RU.md)**

Step-by-step guide to installing **Armada OS** (SteamOS-like ARM64 Linux: **Gamescope + Steam Big Picture + FEX-Emu + Proton ARM64 + Mesa Turnip + KDE Plasma**) on **Xiaomi Pad 5 (`nabu`, 128 GB / 256 GB)** in three modes:
- **Dual-Boot** (**Armada OS + any Android ROM**) — choose your exact storage split in GB;
- **Triple-Boot** (**Armada OS + Windows 11 + any Android ROM**) — preserves Windows EFI automatically;
- **Single-Boot** (**Armada OS only on 100% of storage** — `~110 GB` / `~238 GB`, no Android).

> **Universal Android ROM Compatibility:** works with **any Android ROM** for `nabu` — **MIUI 12.5 / 13 / 14, HyperOS 1 / 2 / 3, LineageOS, crDroid, PixelOS, Evolution X, ArrowOS, Paranoid Android** (stock & custom kernels). Auto-detects the active **A/B slot (`_a` or `_b`)**, preserves `vendor_boot`, and works **even without root in Android** (directly from TWRP / OrangeFox Recovery) or from rooted Android (Magisk / KernelSU / APatch).

All port & hardware optimizations (Linux 7.4 NabuSuper kernel, Adreno 640 `692 MHz` + `8.37 GB/s` DDR, SQE `0x016ee207`, 33W PD/PPS fast charging, 2.6×–4.2× Gamescope rotated Vulkan layer, Big+Prime `4–7` / LITTLE `0–3` isolation, FEX `Multiblock=1`, `+12 dBm` Wi-Fi BDF + 2024 BT firmware + `10–11 ms` gamepad latency, Iris V4L2 VA-API, QDSP6 Hi-Res audio + LDAC HQ, working `/dev/rtc0`) **are baked into the image out of the box**.

---

## Prerequisites

1. **Xiaomi Pad 5 (`nabu`)** (128 GB or 256 GB) with an **Unlocked Bootloader**.
2. **One of the following access methods:**
   - **TWRP / OrangeFox Recovery** *(recommended — NO Android root needed, includes the interactive GB partition wizard!)*: e.g. [Hybrid TWRP for nabu](https://github.com/Kumar-Jy/twrp_device_xiaomi_nabu/releases/tag/mod-hybrid) or OrangeFox (`fastboot boot twrp.img`).
   - **OR booted Android** (if `esp` + `linux`/`win` partitions already exist): USB Debugging enabled + root (**Magisk**, **KernelSU**, or **APatch**).
3. A reliable USB-C cable and a **Windows 10/11**, **macOS**, or **Linux** PC (~15 GB free disk space for temporary rootfs extraction).
4. `adb`, `fastboot`, and `zstd`:
   - **Windows (PowerShell):**
     ```powershell
     winget install Google.PlatformTools Facebook.zstd
     ```
     *(Alternatively, extract [Google Platform Tools](https://developer.android.com/tools/releases/platform-tools) and [zstd for Windows](https://github.com/facebook/zstd/releases) into a `platform-tools\` subfolder next to the scripts.)*
   - **macOS (Terminal):**
     ```bash
     brew install android-platform-tools zstd
     ```
   - **Ubuntu / Debian:**
     ```bash
     sudo apt update && sudo apt install -y adb fastboot zstd
     ```
   - **Fedora:**
     ```bash
     sudo dnf install -y android-tools zstd
     ```

---

## Step 0: Download the Release

Open **[Releases](https://github.com/Tsifrokayf/armada-nabu/releases/latest)** and download **all files into one folder** (e.g. `armada-nabu-install/`):

| File | Purpose |
|---|---|
| `armada-nabu-rootfs.img.zst.part.aa`, `.ab`, `.ac` | Compressed Android-sparse Armada OS rootfs (`4.3 GB` compressed → `9.7 GB` sparse / `11.16 GB` ext4; auto-expands to fill your `linux` partition on first boot) |
| `armada-nabu-dualboot-efi.tar.gz` | **rEFInd** bootloader, **UKI** (`armada-nabu.efi`), `AndroidBootPkg.efi`, **DBKP** patcher, and pure `uefi.img` (for Single-Boot) |
| `armada-nabu.efi` | Standalone UKI image for fast kernel-only updates (`--update-kernel`) without wiping games |
| `armada-nabu-installer-tools.zip` *(or standalone `flash-dualboot.sh`, `flash-dualboot.ps1`, `flash-dualboot.bat`)* | Cross-platform installers, interactive GB partition wizard, kernel updater, and rollback tools |
| `SHA256SUMS.txt` | SHA-256 checksums (verified automatically by the installers) |

If you downloaded `armada-nabu-installer-tools.zip`, extract it into the same folder alongside `.part.*`, `.tar.gz`, and `SHA256SUMS.txt`.

---

## Step 1: Partition Storage & Choose Allocated Size

> [!IMPORTANT]
> Always back up important Android data before modifying partitions!

Choose your scenario:

### Scenario A — Your tablet ALREADY has `esp` and `linux` (or `win`) partitions
If you previously ran Windows / Ubuntu / Fedora / Arch Dual-Boot, **no repartitioning is needed!**
- Your Android `userdata` and `vendor_boot` will remain untouched.
- If both `win` (Windows) and `linux` exist, the installer preserves Windows (`EFI/Microsoft`) and sets up **Triple-Boot (Armada OS + Android + Windows)** automatically.
- If only `win` exists (no `linux`), the installer renames `win` → `linux` and installs Armada OS alongside Android.
- Verify your current partitions and active A/B slot (`_a`/`_b`) non-destructively:
  - **macOS / Linux:** `./flash-dualboot.sh --check`
  - **Windows:** `flash-dualboot.bat` → option **`[5]`**.
- If `esp=1` and (`linux=1` or `win=1`), skip straight to **Step 2**.

### Scenario B — Fresh stock tablet (choose exact GB for Armada OS)
Our installers include an **interactive GB partition wizard** (inspired by Kumar-Jy's Hybrid TWRP `partition` script, run directly from your PC over ADB and dynamically reading the exact `sda30` boundary on both **128 GB** and **256 GB** models):

> [!CAUTION]
> Creating new partitions recreates and **formats Android `userdata`** (erasing Android apps & internal files). System partitions (`sda1..sda30`) are never touched.

1. Reboot into `fastboot` (**Volume Down + Power**) and temporarily boot **TWRP** or **OrangeFox** (e.g. [Hybrid TWRP](https://github.com/Kumar-Jy/twrp_device_xiaomi_nabu/releases/tag/mod-hybrid)):
   ```bash
   fastboot boot twrp-nabu.img
   ```
2. Launch the interactive partition wizard from your PC:
   - **Windows:** `flash-dualboot.bat` → option **`[2]`** *(or `.\flash-dualboot.ps1 -Partition`)*
   - **macOS / Linux:** `./flash-dualboot.sh --partition`
3. Pick a layout and enter **your desired size in GB**:
   - **`[1] Dual-Boot (Android + Armada OS)`** — enter Armada OS size (`25..max GB`, e.g. `55 GB` on 128 GB or `120 GB` on 256 GB); remaining space stays for Android `userdata`.
   - **`[2] Triple-Boot (Android + Windows + Armada OS)`** — enter sizes for Windows (`≥30 GB`) and Armada OS (`≥25 GB`); remaining space stays for Android.
   - **`[3] Single-Boot (Armada OS only)`** — allocates 100% of user storage (`~110 GB` / `~238 GB`) to Armada OS without Android.
4. Review the exact partition summary, confirm with `YES` (a backup `sda_gpt_pre_partition.bak` is automatically pulled to your PC), and wait for formatting to finish.
5. **Reboot Recovery** (*Reboot → Recovery* in TWRP) so the kernel re-reads the new partition table, then proceed straight to **Step 2** (you can install right from TWRP without even booting Android!).

*(Alternative: in [Hybrid TWRP](https://github.com/Kumar-Jy/twrp_device_xiaomi_nabu/releases/tag/mod-hybrid), you can also run `partition` directly on-device via **Advanced → Terminal**.)*

---

## Step 2: Run the Automated Installer

Connect the tablet via USB-C (booted in **TWRP / OrangeFox Recovery** — *no Android root needed* — OR in **any rooted Android** with USB Debugging enabled).

### Dual-Boot / Triple-Boot (Armada OS alongside any Android ROM)
- **Windows 10/11:** run **`flash-dualboot.bat`** → option **`[1]`** *(or `.\flash-dualboot.ps1 -ArtDir .`)*.
- **macOS / Linux:**
  ```bash
  chmod +x flash-dualboot.sh
  ./flash-dualboot.sh .
  ```
  *(If multiple devices are connected, pass `DEVICE_SERIAL=<id> ./flash-dualboot.sh .`)*

The installer automatically:
1. Verifies `SHA256SUMS.txt`, reassembles and decompresses `armada-nabu-rootfs.img.zst.part.*`.
2. Auto-detects the active A/B slot (**`boot_a`** or **`boot_b`**) and backs up `boot_a/b.img`, `vendor_boot_a/b.img`, `esp.img`, and `sda_gpt.bak` to `~/Downloads/nabu_armada_backup` (Windows: `%USERPROFILE%\Downloads\nabu_armada_backup`).
3. Stages **rEFInd + `armada-nabu.efi` + `AndroidBootPkg.efi`** on `esp` (preserving `EFI/Microsoft` for automatic Triple-Boot).
4. Runs `verify_boot` and patches your active Android `boot` image with **DBKP** (leaving `vendor_boot` and `userdata` untouched — compatible with MIUI, HyperOS, LineageOS, crDroid, PixelOS, AOSP, and custom kernels).
5. Reboots into `fastboot`, checks that `linux` is large enough, flashes `linux` + patched `boot`, and reboots into **rEFInd**.

### Single-Boot (Armada OS only, 100% storage, no Android)
If you selected layout `[3] Single-Boot` in Step 1:
- **Windows:** `flash-dualboot.bat` → option **`[3]`** *(or `.\flash-dualboot.ps1 -SingleBoot -ArtDir .`)*.
- **macOS / Linux:** `./flash-dualboot.sh --single-boot .`

---

## Step 3: First Boot & Recommended Settings

1. **rEFInd Boot Menu:**
   - Landscape touch-enabled menu (10s timeout, defaults to **Armada OS**).
   - Entries: **`Armada OS`**, **`Android`** *(plus **`Windows`** if present)*. Navigate via touchscreen or Volume + Power buttons.
2. **Automatic First-Boot Setup:**
   - `x-systemd.growfs` expands the `linux` ext4 filesystem to fill your entire allocated partition.
   - **`armada-nabu-wifi-bdf`** reads your tablet's own `modem` and `bluetooth` partitions once to install factory Xiaomi Pad 5 Wi-Fi RF calibration (`bd_k82g.bin`, `+12 dBm` / `23 dBm` TX) and 2024 Bluetooth firmware (`BTFM.CHE.3.2.1-00244` + `crnv32.bin`). Reboot once after first login so the updated Wi-Fi BDF takes full effect.
3. **Steam Game Mode & Recommended Settings:**
   - Connect to Wi-Fi and sign in to Steam.
   - Open Quick Access Menu (**QAM**, `•••` / **Guide + A** on gamepad):
     - Refresh Rate: **`120 Hz`** (or `60 Hz` for longer battery life);
     - Scaling Filter: **`Linear`** (`2.68 ms/frame`) or **`Sharp` (AMD FSR 1.0)** — accelerated 2.7× (`5.59 ms/frame`) by our Vulkan layer with exact sRGB colors;
     - Armada Power Profile: **`Balanced`** (runs full unthrottled `1.79 / 2.42 / 2.96 GHz` with automatic gaming boost) or **`Performance`**.
   - **Built-In Decky Plugins (open QAM `•••` → Decky plug icon):**
     - **Touch Controls v4 (`Armada Touch Controls`)** — full-screen visual touch layout editor, **Steam Deck** preset (dual touchpads + L4/L5/R4/R5 paddles), **Hybrid FPS** (floating left stick + right-half touch-look), **FlatOut**, per-game saved profiles, online community layouts hub by game & author Steam nickname, auto-hide on BT/USB gamepad.
     - **Power & Thermals (`Nabu Power`)** — Hardware Bypass Charging, Auto-Bypass in Games, `55–100%` charge limit, and live manual GPU/CPU thermal limits.
   - **Gamepad Shortcuts:** `Guide / Home` — Steam Menu; `Guide + A` — Quick Access Menu (QAM); `Guide + X` — On-screen keyboard.
   - **Desktop Mode (KDE Plasma):** *Power → Switch to Desktop* (full 4-way auto-rotation and stylus work automatically).
4. **USB-C SSH Access & Diagnostics:**
   ```bash
   # Check your USB-C ECM interface name (typically en10 on macOS, usb0 on Linux)
   ssh armada@fe80::50:f2ff:fe00:2%en10
   ```
   - Default credentials: **`armada`** / **`armada`** *(change with `passwd`)*.
   - In-place OS & kernel upgrade: `sudo armada-nabu-update`
   - Bypass charging & thermal limit CLI: `nabu-bypass status` / `nabu-bypass on` / `nabu-bypass thermal 82 85`
   - Performance & isolation status: `armada-nabu-perf-status`
   - 33W PD/PPS charging telemetry: `armada-nabu-charge-status`

---

## Step 4: In-Place Upgrades (No Reinstall) & Safe Rollback to Android

### Full In-Place Update (Kernel + Decky Plugins + MangoHud + Configs; Keeps All Games & `/home`)
Already on an older Armada OS build? Open **Konsole** in Desktop Mode or connect via **SSH** and run:
```bash
# Online upgrade from GitHub (works on all previous Armada OS nabu installs):
curl -fsSL https://raw.githubusercontent.com/Tsifrokayf/armada-nabu/main/scripts/update-armada-nabu.sh | sudo bash

# Built-in command (included in current & future releases):
sudo armada-nabu-update

# Offline upgrade from a downloaded armada-nabu-update.tar.gz:
sudo armada-nabu-update /path/to/armada-nabu-update.tar.gz
```
The updater verifies SHA-256, backs up your current `armada-nabu.efi` to `armada-nabu.efi.pre-update`, installs the new kernel & regenerates the UKI, syncs both Decky plugins while preserving user settings, and prompts you to reboot (`sudo reboot`).

### Kernel-Only UKI Update from PC (Preserves Steam Games & Settings)
- **macOS / Linux:** `./flash-dualboot.sh --update-kernel ./armada-nabu.efi`
- **Windows:** `flash-dualboot.bat` → option **`[4]`**
- *(Or from inside Armada OS: `sudo cp armada-nabu.efi /boot/efi/EFI/armada/armada-nabu.efi && sync && sudo reboot`)*

### Full Rollback to Stock Android
Boot into **Fastboot** (**Volume Down + Power**) and run:
- **macOS / Linux:** `./flash-dualboot.sh --restore ~/Downloads/nabu_armada_backup`
- **Windows:** `flash-dualboot.bat` → option **`[6]`**

This restores your original backed-up `boot_a`/`boot_b` and `esp.img`.

---

## Troubleshooting

- **Windows does not see the tablet in `fastboot`:** open *Device Manager* → locate `Android` with a yellow warning icon → *Update Driver* → install **Google USB Driver** (*Android Bootloader Interface*).
- **rEFInd disappeared after an Android OTA update:** the OTA overwrote `boot` (and may have switched active A/B slots). Re-run the installer (or re-patch the new slot's `boot` with DBKP) — your `linux` partition and Steam games remain safe.
- **AOSP / LineageOS fails first boot right after repartitioning:** boot TWRP → *Wipe → Format Data* (type `yes`) so Android initializes FBE encryption for the resized `userdata` partition.
- **33W Fast Charging:** works with Xiaomi 33W+ adapters and standard USB-PD PPS chargers (5–11 V / 3 A); standard non-PPS chargers also charge faster thanks to the `3.0 A` PMIC FCC patch.
