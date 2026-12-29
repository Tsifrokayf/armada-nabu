# Armada OS for Xiaomi Pad 5 (`nabu`)

Экспериментальный порт **[Armada OS](https://github.com/armada-os/armada)** (SteamOS-подобный ARM64 Linux: **Gamescope + Steam Game Mode + FEX-Emu + Proton + Turnip + KDE Plasma**) на **Xiaomi Pad 5 (`nabu`, Snapdragon 860 / SM8150-AC)** с поддержкой **Dual-Boot (HyperOS 3 + Armada OS)** и **быстрой зарядки до 33 Вт**.

## Что сделано и улучшено относительно апстрима

1. **Улучшенное mainline-ядро Linux 7.4 (`nabu/7.4.y`)**:
   - Основано на [Kumar-Jy/linux](https://github.com/Kumar-Jy/linux) (`nabu/7.4.y`) с поддержкой всего железа `nabu` (2.5K 120 Гц NT36523, тач + стилус, Adreno 640 675 МГц + Turnip, 4 динамика CS35L41, Wi-Fi/BT WCN3990, Iris VA-API, датчики, s2idle).
   - **Быстрая зарядка (до 33 Вт)**:
     - Аппаратная помпа **LN8000 2:1** + **USB-PD 9V/3A & PPS 5–12V/3A (33 Вт)** + встроенный демон **`armada-nabu-ppsd`**, динамически ведущий напряжение PPS `2 × Vbat + 0.35 В` с термо- и CV-контролем.
     - Патч `qcom_smb5.c`: поднят PMIC FCC с `1.95 А` до **`3.0 А`** (+54% скорости на обычных зарядках/при низком заряде) и ускорен fallback APSD для USB-PD с `15 с` до **`3 с`**.
     - Работает лимит заряда `charge_control_end_threshold` и телеметрия `armada-nabu-charge-status`.
   - **Оверлей конфига ядра под Armada/Steam/FEX**: `CONFIG_SCHED_CLASS_EXT` (`scx_lavd`/`scx_cosmos`), `USERFAULTFD`, `SECCOMP_FILTER`, `BINFMT_MISC`, `UHID`/`UINPUT`, полный набор драйверов геймпадов (Steam, DualSense/DS4, Xbox `xpad`, Nintendo Switch, Logitech), ZRAM ZSTD (6 ГБ), `exfat`/`ntfs3`.
2. **Интеграция в Armada OS**:
   - Профиль устройства `/usr/lib/armada/devices/xiaomi-nabu.conf` + патчи `device-env` и `power-profiles.conf` под топологию SM8150-AC (`0-3` / `4-7` / `7`, Adreno 640 `675 МГц`).
   - Поворот дисплея `270°` (альбомная ориентация `1600x2560@120Hz`) в Gamescope + KDE Plasma + udev-матрица тача и стилуса (`NVTCapacitiveTouchScreen` / `NVTCapacitivePen`).
   - USB-C Ethernet gadget (`192.168.42.1`) + `sshd` для диагностики по кабелю.
   - Замаскированы несовместимые с Dual-Boot bootc-службы (`armada-bootimg-sync`, `armada-esp-rename`, `bootc-fetch-apply-updates`, `pd-mapper`), чтобы Armada никогда не повредила разделы HyperOS 3.
3. **Dual-Boot с HyperOS 3 (`rEFInd + DBKP`)**:
   - Не трогает `userdata` (HyperOS 3) и `vendor_boot_a` (сохраняет кастомный DTB Android).
   - Использует раздел `linux` (переименованный `win` 53 ГБ) + существующий `esp` с сенсорным меню **rEFInd** (`Armada OS` / `HyperOS 3`).

## Быстрая установка (Dual-Boot)

```bash
chmod +x flash-dualboot.sh
DEVICE_SERIAL=<serial> ./flash-dualboot.sh .
```

Откат обратно на чистый Android/HyperOS 3:
```bash
DEVICE_SERIAL=<serial> ./flash-dualboot.sh --restore ~/Downloads/nabu_armada_backup
```

## Благодарности

- [armada-os/armada](https://github.com/armada-os/armada) — базовый образ Armada OS
- [Kumar-Jy/linux](https://github.com/Kumar-Jy/linux), [Kumar-Jy/nabu-pkgs](https://github.com/Kumar-Jy/nabu-pkgs), [Kumar-Jy/xiaomi-nabu-fedora](https://github.com/Kumar-Jy/xiaomi-nabu-fedora) — драйверы и пакеты Linux 7.4 для Xiaomi Pad 5
- [mengguizzz/armada-pipa](https://github.com/mengguizzz/armada-pipa) и [code002-2/Armadaos](https://github.com/code002-2/Armadaos) — референс портирования Armada OS на планшеты Xiaomi
