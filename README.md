# Armada OS for Xiaomi Pad 5 (`nabu`)

Порт **[Armada OS](https://github.com/armada-os/armada)** (SteamOS-подобный ARM64 Linux: **Gamescope + Steam Game Mode + FEX-Emu + Proton ARM64 + Mesa Turnip + KDE Plasma**) на **Xiaomi Pad 5 (`nabu`, Snapdragon 860 / SM8150-AC)** с поддержкой **Dual-Boot (HyperOS 3 + Armada OS)**, **разгона Adreno 640 до 692 МГц (+35% ПСП DDR)** и **быстрой зарядки до 33 Вт**.

## Что сделано и улучшено относительно апстрима

1. **Улучшенное mainline-ядро Linux 7.4 — NabuSuper Edition (`7.4.0-armada-nabu+`)**:
   - Основано на [Kumar-Jy/linux](https://github.com/Kumar-Jy/linux) (`nabu/7.4.y`) с поддержкой всего железа `nabu` (2.5K 120 Гц NT36523, тач + стилус, Adreno 640 + Mesa Turnip Vulkan 1.3, 4 динамика CS35L41 с DSP-защитой PipeWire, Wi-Fi/BT WCN3990, Iris VA-API, датчики SSC, s2idle).
   - **Портированы оптимизации из Android-ядра NabuSuper**:
     - Вырезан отладочный и трассировочный оверхед апстримного `nabu_defconfig` (`FTRACE`, `FUNCTION_TRACER`, `IRQSOFF_TRACER`, `SCHED_TRACER`, `STACK_TRACER`, `FTRACE_SYSCALLS`, `SLUB_DEBUG`, `DYNAMIC_DEBUG`, `ATH10K_DEBUG`, `PM_DEBUG`) и отсутствующее железо (`WWAN`, `MHI`, `ENA_ETHERNET`, `RC_CORE`, `MTD`, `DVB`) — ядро заметно легче и быстрее на системных вызовах FEX/Proton/DXVK.
     - Сборка под микроархитектуру Kryo 485 / Cortex-A76 (`-mcpu=cortex-a76 -mtune=cortex-a76`, `ARM64_LSE_ATOMICS`, `CC_OPTIMIZE_FOR_PERFORMANCE`).
     - Сеть: **TCP BBR** по умолчанию + планировщики очередей **`FQ` / `FQ-CoDel`**.
     - **Разгон GPU Adreno 640 + память DDR + AdrenoBoost** (`0002`, `0003`, `0004`):
       - Стабильные **`692 МГц`** (`TURBO = 0x180`, 0 hangcheck) + пропускная способность LPDDR4X для GPU **`8.37 ГБ/с`** (`+35%`, 2092 МГц).
       - Портированный `AdrenoBoost` / быстрый devfreq (`polling_ms = 15 мс`, `upthreshold = 35%`, `downdifferential = 15%`, удержание частоты перед idle `50 мс` вместо `1 мс`) и пассивный термопорог GPU **`90°C`** (на уровне CPU, критический `110°C` не тронут).
   - **Быстрая зарядка (до 33 Вт)**:
     - Аппаратная помпа **LN8000 2:1** (`qcom-bms` + `qcom-bms-ln8000`) + **USB-PD 9V/3A & PPS 5–12V/3A (33 Вт)** + встроенный демон **`armada-nabu-ppsd`**, динамически ведущий напряжение PPS `2 × Vbat + 0.35 В` с термо- и CV-контролем.
     - Патч `0001-qcom-smb5-fast-charge-3a-and-faster-pd-ramp.patch`: поднят PMIC FCC с `1.95 А` до **`3.0 А`** (+54% скорости на обычных зарядках/при низком заряде) и ускорен fallback APSD для USB-PD с `15 с` до **`3 с`**.
     - Поддержка лимита заряда (`charge_control_end_threshold`) и телеметрии `armada-nabu-charge-status`.
   - **Оверлей конфига под Armada/Steam/FEX**: `CONFIG_SCHED_CLASS_EXT` + `DEBUG_INFO_BTF`, `USERFAULTFD`, `SECCOMP_FILTER`, `BINFMT_MISC`, `UHID`/`UINPUT`, полный набор драйверов геймпадов (Steam, DualSense/DS4, Xbox `xpad`, Nintendo Switch, Logitech), ZRAM ZSTD (`5.3 ГБ`) + MGLRU, USB-C ECM/RNDIS gadget, `exfat`/`ntfs3`, `/proc/config.gz`.
2. **Жёсткая изоляция ядер и игровая оптимизация (`armada-nabu-isolator`)**:
   - **Игры строго на мощных ядрах Big+Prime (`4–7`, `2.42 / 2.96 ГГц`) + динамический Prime-пиннинг**:
     - Ни один поток игры не попадает на слабые A55 `0–3` (емкость `294` против `837/1024`); активны `WINE_CPU_TOPOLOGY`, `FEX Fast` (`TSOEnabled=0`), `EEVDF`, `nice=-10` и `ionice BE 0`.
     - Самый горячий поток игры (главный поток движка или `dxvk-cs`, замеряется каждые 2 с по дельте тиков `/proc/*/task/*/stat` с гистерезисом `15%`) автоматически закрепляется на **Prime-ядре `7` (`2.96 ГГц`)**; при нагрузке `≥60%` остальные потоки игры уводятся на 3 выделенных Big-ядра `4–6` (`2.42 ГГц`), чтобы никто не вытеснял главный поток с Prime-ядра.
   - **Полная разгрузка ОС и фона на малые ядра (`0–3`, `1.79 ГГц`)**:
     - Постоянно на `0–3`: все аппаратные прерывания (`ARMADA_IRQ_CORES=0-3`), unbound kernel workqueues (`cpumask=0f`), весь `system.slice`, `pipewire` / `pipewire-pulse` / `wireplumber`.
     - Во время игры на `0–3`: `gamescope-wl` (`nice=-15`), `Xwayland` (`nice=-5`), `steam` (`nice=5`), все 8 процессов `steamwebhelper` (`nice=10`, idle I/O).
     - Плюс активный игровой буст железа (полки CPU `1.29/1.40 ГГц`, `rate_limit_us=500`, GPU полка `499 МГц` / `10 мс`, UFS 3.1 `300 МГц` без `clkgate`/`hibern8` и мягкое сжатие `system.slice` в ZSTD ZRAM) с **15-секундным дебаунсом** возврата в тихий режим при выходе из игры.
   - Очередь UFS 3.1 (`scheduler=none`, `rq_affinity=2`, `read_ahead_kb=256`), VM/sysctl (`vfs_cache_pressure=50`, `compaction_proactiveness=0`, `sched_autogroup_enabled=0`), Hi-Res PipeWire (`44.1–192 кГц`) и утилита диагностики `armada-nabu-perf-status`.
   - **Исправление 5.4× просадки GPU Adreno 640 в Proton 11 ARM64 / Mesa Turnip** (`/etc/armada/game-tweaks.json` + `/etc/environment.d/90-armada-nabu-turnip.conf`):
     - Отключён дефолтный для Steam Frame (Adreno 750) флаг `tu_override_uncached_as_cache_coherent=false`: на не-когерентном SMMU SM8150 (`2ca0000.iommu: non-coherent table walk`) он принудительно переводил все write-combined текстуры и рендер-таргеты в `MSM_BO_CACHED_COHERENT` с массовым снупингом CPU-кэшей и ронял FPS в 5.4× (`4.2 → 22.8 FPS` в FlatOut Ultimate Carnage CE при `1440×900` Ultra).
     - Отключены VR-слои Steam Frame (`STEAM_LAUNCH_WRAPPER_RPO=0`, `STEAM_LAUNCH_WRAPPER_FDM=0`, `VK_LOADER_LAYERS_DISABLE=VK_LAYER_VALVE_rpo,VK_LAYER_VALVE_fdm_injection`).
   - **Ускорение повёрнутого композитора Gamescope в 4×–12× (`libVkLayer_armada_nabu_gs_opt.so` + `90-armada-nabu.lua`)**:
     - На Adreno 640 (A6xx) аппаратно отсутствует `supports_uav_ubwc`, поэтому выходной буфер `1600×2560` для `cs_composite_blit` всегда `LINEAR` (`pitch = 6400 Б`). В стоковом Gamescope тайл `8×8` при повороте на 90° (`--force-orientation right`) пишет вертикально с шагом `6400 Б` между соседними потоками вейва, выполняет программный 4× `textureGather` билинейный фильтр и 1D/3D-LUT на каждый пиксель, съедая **`11.33–14.3 мс/кадр`** (`26.3%` GPU при 22 FPS и **`67.2%` GPU при 60 FPS**).
     - Специализированный 16 КБ Vulkan-слой `VK_LAYER_ARMADA_nabu_gs_opt` (активен строго для `/usr/bin/gamescope`, валидирован `spirv-val`) прозрачно переписывает **и `cs_composite_blit` (`8×8`, `ЛИНЕЙН.`), и `cs_composite_rcas_16x16` (`16×16`, `РЕЗК.` / AMD FSR 1.0 / Qualcomm SGSR)**:
       - меняет `LocalSize(8,8,1)` и `LocalSize(16,16,1)` на транспонированный **`LocalSize(32,4,1)`** (128 потоков = полный вейвфронт Adreno 640, 32 горизонтальных пикселя подряд = полная 128-байтная кэш-линия) и ремапит `vkCmdDispatch`;
       - для SDR-пайплайнов (`c_output_eotf == 0`) отключает избыточный `17×17×17` 3D-LUT и переводит сэмплирование на аппаратный билинейный `textureLod`, **полностью сохраняя аппаратный `sRGB → linear` декод, линейный альфа-блендинг, `FsrRcasF`-резкость и точный `linearToSrgb` на выходе** (никакого провала гаммы и переконтраста; внешние HDR-дисплеи с `c_output_eotf != 0` автоматически используют полный 3D-LUT).
     - Дополнительно `90-armada-nabu.lua` отключает лишние на IPS LCD `upscale_preemptive` и `paint_mura_plane`.
     - **Результат на живом железе (Adreno 640 @ 692 МГц, `1280×800 → 2560×1600 @ 60 Гц`):**
       - **`ЛИНЕЙН.` (`Linear`)**: `11.33 мс/кадр` → **`2.68 мс/кадр`** (**`4.2×` быстрее**, `7.7%` GPU в FlatOut; доля GPU, отданная игре, выросла с `74.3%` до **`92.2%`**);
       - **`РЕЗК.` (AMD FSR 1.0)**: `~15.4 мс/кадр` → **`5.59 мс/кадр`** (**`2.7×` быстрее**, экономия ~10 мс на каждом кадре при 100% оригинальных цветах и резкости);
       - **`SGSR` (Qualcomm)**: `~15.4 мс/кадр` → **`5.82 мс/кадр`** (**`2.6×` быстрее**).
   - Снято занижение частот CPU в профиле `balanced` (`schedutil` на полные **`1.79 / 2.42 / 2.96 ГГц`** вместо дефолтного `conservative`).
3. **Экран, тачскрин и датчики (Gamescope + KDE Plasma)**:
   - Альбомная ориентация `2560x1600@120Hz` (`--force-orientation right --custom-refresh-rates 60,120 --fake-output-mm 236x148`) в Steam Game Mode.
   - Динамический хук `nabu-touch-matrix` (`gamescope-session-plus@.service.d/99-nabu-touch-matrix.conf`): применяет матрицу поворота SPI-тача (`0 1 0 -1 0 1`) на время сессии Gamescope и автоматически снимает её при переходе в KDE Plasma Desktop, чтобы работала полноценная 4-сторонняя автоповоротная ориентация.
   - Исправленный стек датчиков (`hexagonrpcd-sdsp` с drop-in `10-nabu-slpi.conf` + `libssc-0.4.4-3` + `iio-sensor-proxy-3.9-7`): активны акселерометр, датчик освещённости и приближения.
   - **Исправлен слабый приём Wi-Fi и старая прошивка Bluetooth (WCN3990 / `ath10k_snoc` + `btqca`)**: сервис `armada-nabu-wifi-bdf` автоматически извлекает из заводских разделов Xiaomi Pad 5 (`modem_a` и `bluetooth_a`) RF-калибровку Wi-Fi (`bd_k82g.bin` → `board-2.bin`, `+12 дБм` и `23 dBm` TX) и свежую заводскую прошивку Bluetooth 2024 года (`crbtfw32.tlv` `BTFM.CHE.3.2.1-00244` + откалиброванный `crnv32.bin` вместо `BTFM.CHE.3.2.0` 2019 года).
   - **Низкая задержка Bluetooth-геймпадов (WCN3990 + BlueZ + `hidp` + `hidraw`)**:
     - Отключён L2CAP ERTM (`options bluetooth disable_ertm=1`), Classic BR/EDR HID переведён с userspace `uhid` прямо в ядро (`UserspaceHID=false` → `hidp.ko`), открыт прямой доступ Steam к `/dev/hidraw*` (`61-armada-nabu-bt-hidraw.rules`), для BLE-геймпадов выставлен минимальный интервал опроса `7.5 мс` (`Min/MaxConnectionInterval=6`, `ConnectionLatency=0`, `NotifyMultiple=false`).
     - `bluetooth.service` и `inputplumber.service` защищены от выгрузки в ZRAM (`MemorySwapMax=0`, `MemoryLow=32M`, `Nice=-10`).
     - При подключении любого Bluetooth HID-устройства `armada-nabu-isolator` автоматически выключает **HCI Sniff/Hold** (`LinkPolicy=0x0001`, `Exit Sniff Mode`), согласует **`HCI_QoS_Setup` (`3.75 мс`, вдвое снижает интервал опроса ACL с `21–25 мс` до стабильных `10–11 мс` / 92 Гц)**, снимает ядерный сглаживающий фильтр стиков (`EV_ABS fuzz=0`) и продлевает таймер сна UART Qualcomm IBS (`tx_idle_delay=60 с`, `wake_retrans=10 мс`).
   - USB-C Ethernet gadget + `sshd` для диагностики по кабелю, `0` упавших systemd-юнитов.
4. **Dual-Boot с HyperOS 3 (`rEFInd + DBKP`)**:
   - Не трогает `userdata` (HyperOS 3) и `vendor_boot_a` (сохраняет кастомный DTB Android).
   - Использует раздел `linux` (переименованный `win` ~53 ГБ, авторасширение через `x-systemd.growfs`) + существующий `esp` с сенсорным меню **rEFInd** (`Armada OS` / `HyperOS 3`).
   - Образ `armada-nabu-rootfs.img` собирается в формате **Android sparse (`img2simg`)** для надёжной прошивки через `fastboot` на macOS, Linux и Windows.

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
