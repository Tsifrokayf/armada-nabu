# Armada OS for Xiaomi Pad 5 (`nabu`)

**[English](README_EN.md) | [Русский](README.md)**

Порт **[Armada OS](https://github.com/armada-os/armada)** (SteamOS-подобный ARM64 Linux: **Gamescope + Steam Game Mode + FEX-Emu + Proton ARM64 + Mesa Turnip + KDE Plasma**) на **Xiaomi Pad 5 (`nabu`, Snapdragon 860 / SM8150-AC, Adreno 640, 6 ГБ RAM, 128/256 ГБ UFS 3.1)** с поддержкой **Dual-Boot / Triple-Boot с любой Android-прошивкой (MIUI 12.5–14, HyperOS 1–3, LineageOS, crDroid, PixelOS, AOSP) и Single-Boot (100% диска)**, интерактивным выбором размера раздела в ГБ, глубокой оптимизацией железа и готовыми установщиками.

> **[Подробная инструкция по установке (Windows / macOS / Linux) → INSTALL_RU.md](INSTALL_RU.md)**  
> **[Скачать готовую сборку и установщики → GitHub Releases](https://github.com/Tsifrokayf/armada-nabu/releases/latest)**

---

## Что сделано для работы порта на Xiaomi Pad 5 (`nabu`)

1. **Mainline-ядро Linux 7.4 + Unified Kernel Image (`7.4.0-armada-nabu`)**:
   - На базе [Kumar-Jy/linux](https://github.com/Kumar-Jy/linux) (`nabu/7.4.y`) собрано полноценное ядро с поддержкой всего железа `nabu`: дисплей 2.5K 120 Гц (NT36523), тачскрин и стилус, Adreno 640 + Mesa Turnip Vulkan 1.3, 4 динамика CS35L41 с DSP-защитой PipeWire, Wi-Fi/Bluetooth WCN3990, аппаратный видеодекодер Qualcomm Iris, SLPI-датчики, фронтальная камера `ov8856`, глубокий сон `s2idle`.
   - Конфигурация ядра расширена под требования Steam/Armada/FEX и запуск Android-приложений (Lepton): `SCHED_CLASS_EXT` + `DEBUG_INFO_BTF`, `USERFAULTFD`, `SECCOMP_FILTER`, `BINFMT_MISC`, `ANDROID_BINDER_IPC_RUST`, `EROFS_FS`, `NABU_VIRTUAL_ALS`, `UHID`/`UINPUT`, полный набор драйверов геймпадов (Steam, DualSense/DS4, Xbox `xpad`, Switch, Logitech), ZRAM `zstd` (`5.3 ГБ`) + MGLRU, USB-C Ethernet gadget, `exfat`/`ntfs3`, `/proc/config.gz`.
   - Автоматическая сборка **UKI** (`armada-nabu.efi` = `vmlinuz` + `dracut` initramfs с ранними прошивками + `sm8150-xiaomi-nabu.dtb` + `cmdline`) и безопасная интеграция в профиль Armada (`device-env`, `xiaomi-nabu.conf`, `device-quirks`, маскировка конфликтующих handheld/bootc-юнитов).
2. **Экран 2.5K 120 Гц, тачскрин, двухсенсорная автояркость и автоповорот**:
   - Нативная альбомная ориентация `2560×1600 @ 60/120 Гц` (`--force-orientation right --custom-refresh-rates 60,120 --fake-output-mm 236x148`) в Steam Game Mode.
   - Динамический хук **`nabu-touch-matrix`**: применяет матрицу поворота SPI-тача (`0 1 0 -1 0 1`) на время сессии Gamescope и автоматически снимает её при переключении в **KDE Plasma Desktop**, чтобы работала полноценная 4-сторонняя автоориентация.
   - **Двухсенсорная адаптивная яркость в реальном времени (`nabu-als-bridge` + патч `0006`)**: на Xiaomi Pad 5 датчик освещённости находится сзади у вспышки и «прыгает» от руки/чехла. Сервис `nabu-als-bridge` использует минимальное разрешение фронтальной камеры (`ov8856`, патч `0007` убирает спам в dmesg) как основной стабильный сенсор и объединяет его с задним ALS в единый виртуальный IIO-датчик, подключённый напрямую к нативному тумблеру **Адаптивной яркости** в SteamOS (`STEAM_ENABLE_DYNAMIC_BACKLIGHT=1`).
   - Починен стек датчиков Qualcomm SSC (`hexagonrpcd-sdsp` с drop-in `10-nabu-slpi.conf` без гонок при загрузке + `libssc-0.4.4-3` + `iio-sensor-proxy-3.9-7` + `nabu-autobrightness`).
3. **Встроенные Decky-плагины (автоматический RU / EN по языку системы) и полный оверлей MangoHud**:
   - **Наэкранный геймпад v4.2 (`Armada Touch Controls`)**: мультитач-контроллер поверх игр с нулевым падением FPS (слой Gamescope `notificationWindow`, пружинная физика, плавающие стики, защитное «мёртвое» кольцо вокруг стиков, кнопка быстрого скрытия 👁 в верхней панели и мгновенное автоскрытие при открытии Steam Menu / Decky QAM):
     - **Полностью кастомный редактор в стиле Steam Link (Android)**: визуальный лоток всех 27 элементов с перетаскиванием прямо на холст (`drag-out`), изменение размера за угловые маркеры и 2-пальцевым pinch, корзина при перетаскивании, инспектор каждой кнопки с RGBA-палитрой/прозрачностью, формой (Авто/Круг/Прямоугольник), режимом удержания/переключателя (`Toggle Latch`) и привязкой действий, плюс меню `•••` (Копировать/Вставить раскладку, базовые пресеты, очистка экрана).
     - **Геймпад в стиле Steam Deck** с двумя квадратными сенсорными тачпадами (`PAD L` / `PAD R`: мышь с тап-кликом, камера, D-Pad или скролл) и задними лепестками `L4/L5/R4/R5`.
     - **Гибридный режим мобильных шутеров (`Hybrid FPS`)**: плавающий левый стик + вся правая половина экрана как зона сенсорного обзора (режим **Правый стик** для любых игр или **Мышь 1:1** для ПК-шутеров).
     - **Автоподбор по жанру + личные профили по играм**: сохранение раскладки, прозрачности, размера, режима и чувствительности обзора/тачпадов отдельно под каждую игру, автоскрытие при подключении BT/USB-геймпада.
     - **Онлайн-база раскладок сообщества (как в Steam Input)**: просмотр и скачивание конфигов по играм с отображением **автора по Steam-нику**, выгрузка своих раскладок в общую базу в один клик (или через код `ARMADA1:...` / GitHub).
   - **Питание и Температуры (`Nabu Power` + CLI `nabu-bypass`)**: аппаратная **обходная зарядка** PM8150B SMB5 (питает планшет напрямую от USB-C без заряда АКБ, защита от разряда <21%), **Авто-обход в играх**, **лимит заряда 55–100%** (также починен нативный слайдер SteamOS `BatteryChargeLimit1` через `sm8150.toml`), и **ручная настройка термолимитов GPU (`65–92°C`) и CPU (`65–95°C`)** с пресетами (*Тихий / Баланс / Сток / Макс*) и живой телеметрией.
   - **Автооптимизатор игр v2 (`Armada Auto-Optimizer` + CLI `armada-game-opt`)**: аппаратно-осведомлённый автоподбор настроек для всех игр Steam через нативный хук `armada_launch_plugins`, фоновый наблюдатель за **свежеустановленными играми** (`StateFlags == 4`) и панель Decky QAM (RU / EN): анализирует бинарники (`PE32`/`PE32+`/`ELF`), движок и API (`D3D8–12`/`Vulkan`/`OpenGL`), находит **точки взаимодействия в конфигах графики игр по механике NVIDIA App** (адаптеры под *FlatOut UC* `options.cfg`, *FromSoftware* `GraphicsConfig.xml`, *Factorio* `config.ini`, *Unreal Engine* `GameUserSettings.ini` + универсальный эвристический сканер `.ini/.cfg/.xml/.json` с авто-бэкапом `.orig.bak`), применяет принудительное разрешение Steam/Gamescope, даёт кнопку оптимизации **отдельно для каждой игры** и полные **расширенные ручные настройки** (Proton, FEX, ядра CPU, скейлер Gamescope, `DXVK floatEmulation`/Present Mode/Latency/Threads/Async, LAA, Turnip fix и индивидуальные эффекты графики), а также показывает живую телеметрию узкого места (*GPU игры vs Gamescope vs Big+Prime CPU*).
   - **Полноценный график MangoHud (`libnabu-mango-shim.so` + `nabu-hud-batt` + `/etc/MangoHud/presets.conf`)**: показывает реальную частоту Adreno 640 (`257–692 МГц`), загрузку и температуру GPU/CPU (`cpu7_bottom_thermal`), заряд, оставшееся время, **температуру батареи (`°C`) и живые ватты (`USB W` / `BYPASS` / разряд `W`)** на всех уровнях оверлея Steam (`1–4`) без мёртвых десктопных нулей (`0°C Jnc`/`0 RPM`/`0mV`).
4. **Исправлены заводские баги железа, геймпадов и сети в Linux**:
   - **PMIC RTC (`/dev/rtc0`) и контроллер батареи `qcom-fg` (патч `0005`)**: исправлен баг апстримного Linux 7.4 в `drivers/nvmem/qcom-spmi-sdam.c` (`sdam_config.size = 128` → `231`), полностью восстановивший аппаратные часы `/dev/rtc0` и персистентность калибровки АКБ в `qcom-fg`.
   - **Аппаратное декодирование видео Qualcomm Iris (V4L2 / VA-API)**: udev-симлинки `/dev/video-dec0` и `/dev/video-enc0` (`60-media.rules`) + `LIBVA_DRIVER_NAME=msm`.
   - **DirectInput / Steam Input в играх Proton (`98-nabu-hide-touchpad-joystick.rules` + `PROTON_DISABLE_HIDRAW`)**: скрыт фантомный джойстик тачпада клавиатуры `3206:3ffc` и запрещён обход Steam Input через `hidraw` в Wine — все игры (включая *Dark Souls II* и старые DirectInput-проекты) стабильно работают как с BT-геймпада, так и с наэкранного геймпада.
   - **Исправлен слабый Wi-Fi (`+12 дБм` / `23 dBm` TX), PMTU и прошивка Bluetooth 2024 года (`armada-nabu-wifi-bdf`)**: автоизвлечение `bd_k82g.bin` → `board-2.bin` (`866.7 Мбит/с`) и прошивки Bluetooth 2024 (`BTFM.CHE.3.2.1-00244` + `crnv32.bin`) из разделов планшета; включён RFC 4821 `net.ipv4.tcp_mtu_probing=1` (чинит зависание загрузок Android-приложений в Armada Store на сетях с уменьшенным MTU).
   - **Исправлены отказы `fork()` под Steam/Proton (`TasksMax=infinity`)**: убран жёсткий лимит PID-контроллера cgroups для `user-.slice` и `gamescope-session-plus@`.
5. **Универсальный Multi-Boot с любой Android-прошивкой (`rEFInd + DBKP`) и выбор размера раздела**:
   - **Совместим со всеми Android-прошивками для `nabu`**: MIUI 12.5 / 13 / 14, HyperOS 1 / 2 / 3, LineageOS, crDroid, PixelOS, Evolution X, ArrowOS, стоковые и кастомные ядра. Автоопределение активного A/B-слота (`_a` / `_b`), сохранение `vendor_boot` и `userdata`, работа как из Android с root (Magisk/KernelSU/APatch), так и **без root в Android** напрямую из TWRP / OrangeFox.
   - **Интерактивный мастер разметки памяти (`--partition`)**: выбор точного объёма в ГБ на моделях 128 ГБ и 256 ГБ для **Dual-Boot** (Android + Armada OS), **Triple-Boot** (Android + Windows + Armada OS с сохранением `EFI/Microsoft`) или **Single-Boot** (100% диска под Armada OS).
   - Сенсорное альбомное меню **rEFInd** (`Armada OS` / `Android` / опционально `Windows`), авторасширение раздела `linux` (`x-systemd.growfs`), Android-sparse образ для `fastboot` на Windows, macOS и Linux, а также USB-C Ethernet + SSH (`armada@fe80::50:f2ff:fe00:2`).

---

## Что сделано для ускорения и оптимизации работы

1. **Ядро NabuSuper Edition — разгон GPU/DDR, вырезка мусора, быстрая зарядка 33 Вт**:
   - **Деблоат и компиляция под Kryo 485 (`-mcpu=cortex-a76`)**: вырезаны `FTRACE`, `FUNCTION_TRACER`, `IRQSOFF_TRACER`, `SCHED_TRACER`, `STACK_TRACER`, `SLUB_DEBUG`, `DYNAMIC_DEBUG`, `ATH10K_DEBUG`, `PM_DEBUG`, `audit=0` и отсутствующее на планшете железо (`WWAN`, `MHI`, `RC_CORE`, `MTD`, `DVB`). Включены `ARM64_LSE_ATOMICS`, **TCP BBR** + **`FQ` / `FQ-CoDel`**.
   - **Разгон GPU Adreno 640 + память LPDDR4X + AdrenoBoost (`0002`, `0003`, `0004`)**:
     - Стабильные **`692 МГц`** (`TURBO = 0x180`, 0 зависаний GPU) + пропускная способность DDR для GPU **`8.37 ГБ/с`** (`+35%`, `2092 МГц`).
     - Портированный `AdrenoBoost` / быстрый devfreq (`polling_ms = 15 мс`, `upthreshold = 35%`, `downdifferential = 15%`, удержание частоты перед idle `50 мс` вместо `1 мс`) и настраиваемый пассивный термопорог GPU **`87°C` / hot `90°C`** (критический `110°C` не изменён; в плагине **Nabu Power** пороги GPU `65–92°C` и CPU `65–95°C` меняются на лету).
   - **Свежий микрокод Adreno 640 SQE `0x016ee207`**: удалён устаревший несжатый `a630_sqe.fw` (`0x016ee190`, май 2025), перекрывавший более свежий `a630_sqe.fw.xz` (`0x016ee207`) + `a640_gmu.bin.xz` (`GMU v2.0.261`) из `qcom-firmware`.
   - **Быстрая зарядка до 33 Вт + Обходная зарядка**: аппаратная помпа **LN8000 2:1** + **USB-PD 9V/3A & PPS 5–12V/3A** под управлением демона **`armada-nabu-ppsd`** (`2 × Vbat + 0.35 В`, термо- и CV-контроль, совместимость со сторонними блоками USB-A 90–100 Вт и повербанками), патч **`0001`** (PMIC FCC поднят с `1.95 А` до **`3.0 А`**, USB-PD APSD fallback **`2.5 с`**) и аппаратный режим **Bypass Charging** (питание от сети без заряда батареи).
2. **Исправление 5.4× просадки Adreno 640 в Proton 11 ARM64 / Turnip**:
   - В `/etc/armada/game-tweaks.json` и `/etc/environment.d/90-armada-nabu-turnip.conf` отключён дефолтный для Adreno 750 (Steam Frame) флаг **`tu_override_uncached_as_cache_coherent=false`**: на не-когерентном SMMU SM8150 он вызывал снупинг CPU-кэшей на каждой текстуре и ронял FPS в **5.4×** (`4.2 → 22.8 FPS` в *FlatOut Ultimate Carnage CE* при `1440×900` Ultra). Отключены несовместимые VR-слои `VK_LAYER_VALVE_rpo` и `VK_LAYER_VALVE_fdm_injection`.
3. **Ускорение повёрнутого композитора Gamescope в 2.6×–4.2× (`libVkLayer_armada_nabu_gs_opt.so` + `90-armada-nabu.lua`)**:
   - Из-за отсутствия `supports_uav_ubwc` на Adreno 640 стоковый Gamescope при повороте экрана на 90° (`1600×2560 LINEAR`) тратил `11.33–15.4 мс/кадр` (до `67%` GPU при 60 FPS).
   - Специализированный 16 КБ Vulkan-слой `VK_LAYER_ARMADA_nabu_gs_opt` (валидирован `spirv-val`, активен только для `/usr/bin/gamescope`) переписывает **`cs_composite_blit` (`ЛИНЕЙН.`)** и **`cs_composite_rcas_16x16` (`РЕЗК.` FSR / `SGSR`)** на транспонированный **`LocalSize(32,4,1)`** (полная 128-байтная кэш-линия Adreno 640) и аппаратный билинейный `textureLod` в SDR с **сохранением точного `sRGB ↔ linear` декода/энкода и резкости `FsrRcasF`**:
     - **`ЛИНЕЙН.` (`Linear`)**: `11.33 мс` → **`2.68 мс/кадр`** (**`4.2×` быстрее**, доля GPU для самой игры выросла с `74.3%` до **`92.2%`**);
     - **`РЕЗК.` (AMD FSR 1.0)**: `~15.4 мс` → **`5.59 мс/кадр`** (**`2.7×` быстрее**);
     - **`SGSR` (Qualcomm)**: `~15.4 мс` → **`5.82 мс/кадр`** (**`2.6×` быстрее**).
4. **FEX-Emu `Multiblock=1` (+29–47% скорости x86/x64 CPU)**:
   - В `/usr/share/fex-emu/Config.json` включён кросс-блочный JIT-компилятор `"Multiblock": "1"` (при сохранении `FEX Fast` и `thunks` Vulkan/GL/DRM). Живой A/B-замер на Snapdragon 860 показал ускорение x86_64 CPU-нагрузки на **`+47%`** в простое (`4367 → 2965 мс`) и **`+29%`** под активной игрой (`4314 → 3338 мс`).
5. **Жёсткая изоляция ядер и динамический Prime-пиннинг (`armada-nabu-isolator`)**:
   - **Игры строго на мощных ядрах Big+Prime (`4–7`, `2.42 / 2.96 ГГц`)**: ни один поток игры не попадает на слабые A55 `0–3`; активны `WINE_CPU_TOPOLOGY`, `EEVDF`, `nice=-10`, `ionice BE 0`.
   - **Динамический Prime-пиннинг**: каждые 2 секунды самый горячий поток игры (движок или `dxvk-cs`) закрепляется на **Prime-ядре `7` (`2.96 ГГц`)**; при нагрузке `≥60%` остальные потоки переводятся на `4–6`, чтобы не вытеснять главный поток.
   - **Полная разгрузка ОС и фона на LITTLE (`0–3`, `1.79 ГГц`)**: аппаратные IRQ (`ARMADA_IRQ_CORES=0-3`), unbound workqueues (`cpumask=0f`), `system.slice`, `pipewire`/`wireplumber`, а во время игры — `gamescope-wl`, `Xwayland`, `steam` и все процессы `steamwebhelper`.
   - **Игровой буст + 15-секундный дебаунс**: во время игры поднимаются полки CPU/GPU и UFS 3.1 (`300 МГц` без `clkgate`/`hibern8`), мягко сжимается `system.slice` в ZSTD ZRAM; возврат в тихий режим происходит через 15 секунд после выхода из игры. Снято занижение частот в профиле `balanced` (`schedutil` на полные `1.79 / 2.42 / 2.96 ГГц`).
6. **Минимальная задержка Bluetooth-геймпадов (92 Гц / `10–11 мс` ACL, 3–6 мс до Steam UI)**:
   - Отключён L2CAP ERTM (`disable_ertm=1`), Classic BR/EDR HID переведён в ядерный `hidp.ko` (`UserspaceHID=false`), прямой доступ Steam к `/dev/hidraw*` (`61-armada-nabu-bt-hidraw.rules`), BLE-интервал `7.5 мс`, `bluetooth` и `inputplumber` защищены от выгрузки в swap (`MemorySwapMax=0`, `Nice=-10`).
   - При подключении любого BT-геймпада `armada-nabu-isolator` автоматически: отключает HCI Sniff/Hold (`LinkPolicy=0x0001`), согласует **`HCI_QoS_Setup` до аппаратного пола WCN3990 `2.5 мс`** (снижает интервал опроса с `21–25 мс` до **`10–11 мс`**, `0` провалов `>20 мс`), выставляет **`Automatic Flush Timeout = 10 мс`**, фиксирует питание UART (`c8c000.serial power/control=on`), переносит **BT UART IRQ 164 на чистое ядро `CPU 3`**, убирает двойную мёртвую зону стиков (`EV_ABS fuzz=0` и **`flat=0`**) и продлевает IBS UART sleep до `60 с`.
7. **Память 6 ГБ RAM, накопитель UFS 3.1 и звук QDSP6 / Bluetooth HQ**:
   - **Память (`90-armada-nabu-mm.conf`, `99-nabu-zram.conf`, `99-nabu-super.conf`)**: ZRAM `zstd` (`5.3 ГБ`, реальное сжатие ~`5.5×`), `THP=madvise`, `defrag=defer+madvise`, `MGLRU min_ttl_ms=1000`, `vfs_cache_pressure=50`, `compaction_proactiveness=0`, `sched_autogroup_enabled=0`.
   - **UFS 3.1 (`60-nabu-ufs-iosched.rules`)**: `scheduler=none`, `rq_affinity=2`, `read_ahead_kb=256`.
   - **Звук (`99-nabu-hires.conf`, `60-nabu-bluez-hq.conf`)**: PipeWire настроен под аппаратный период QDSP6 (`quantum=480` = `10 мс`, `min=240`, `max=1920`, `power-of-two=false`, `44.1–192 кГц` — **`0` xruns** под нагрузкой в играх), а WirePlumber включает Bluetooth-кодеки **LDAC HQ (990 кбит/с)**, **LC3**, **SBC-XQ** и **AAC** с аппаратной регулировкой громкости.

---

## Быстрая установка (Dual-Boot / Triple-Boot / Single-Boot)

Полная инструкция с выбором объёма памяти, подготовкой разделов, настройкой и откатом находится в **[INSTALL_RU.md](INSTALL_RU.md)**.

- **Windows 10/11:** скачайте файлы из [Releases](https://github.com/Tsifrokayf/armada-nabu/releases/latest) в одну папку и запустите **`flash-dualboot.bat`**:
  - `[2]` — разметка памяти с выбором точного объёма в ГБ (в TWRP / OrangeFox);
  - `[1]` — установка Dual-Boot / Triple-Boot рядом с любым Android;
  - `[3]` — установка Single-Boot (100% диска только под Armada OS);
  - `[4]` — обновление только ядра UKI (`armada-nabu.efi`, игры сохраняются);
  - `[6]` — откат на чистый Android.
- **macOS / Linux:**
  ```bash
  chmod +x flash-dualboot.sh
  ./flash-dualboot.sh --partition          # (если разделы ещё не созданы — выбор объёма в ГБ в TWRP)
  ./flash-dualboot.sh .                    # Dual-Boot / Triple-Boot с любым Android
  ./flash-dualboot.sh --single-boot .      # Single-Boot (весь диск под Armada OS)
  ./flash-dualboot.sh --update-kernel      # Обновление только ядра (игры сохраняются)
  ./flash-dualboot.sh --restore ~/Downloads/nabu_armada_backup
  ```

---

## Обновление уже установленной Armada OS (без потери игр и данных)

Если у вас уже стоит предыдущая версия Armada OS для `nabu`, переустанавливать систему **не нужно** — встроенный обновлятор обновит ядро Linux 7.4, UKI (с резервной копией), все Decky-плагины (*Наэкранный геймпад*, *Nabu Power* и *Автооптимизатор игр*), MangoHud, двухсенсорную автояркость и все системные фиксы одной командой прямо на планшете (в Konsole или по SSH):

```bash
# Онлайн-обновление с GitHub (для старых сборок без встроенной команды):
curl -fsSL https://raw.githubusercontent.com/Tsifrokayf/armada-nabu/main/scripts/update-armada-nabu.sh | sudo bash

# В новых сборках достаточно одной встроенной команды:
sudo armada-nabu-update

# Офлайн-обновление (если скачали armada-nabu-update.tar.gz из Releases):
sudo armada-nabu-update /path/to/armada-nabu-update.tar.gz

# Проверить установленную и последнюю версию без изменений:
armada-nabu-update --check
```

---

## Сборка из исходников

```bash
# Сборка rootfs + UKI + rEFInd/DBKP с потоковой компрессией в части <=1900 МБ:
OUTPUT_FORMAT=zst-parts ./scripts/build-rootfs-local.sh ./output

# Сборка OTA-пакета обновления (armada-nabu-update.tar.gz + .sha256):
./scripts/build-update-bundle.sh ./output

# Либо обычный Android-sparse файл armada-nabu-rootfs.img:
./scripts/build-rootfs-local.sh ./output
```

---

## Благодарности

- [armada-os/armada](https://github.com/armada-os/armada) — базовый образ Armada OS
- [Kumar-Jy/linux](https://github.com/Kumar-Jy/linux), [Kumar-Jy/nabu-pkgs](https://github.com/Kumar-Jy/nabu-pkgs), [Kumar-Jy/xiaomi-nabu-fedora](https://github.com/Kumar-Jy/xiaomi-nabu-fedora) — драйверы и пакеты Linux 7.4 для Xiaomi Pad 5
- [mengguizzz/armada-pipa](https://github.com/mengguizzz/armada-pipa) и [code002-2/Armadaos](https://github.com/code002-2/Armadaos) — референс портирования Armada OS на планшеты Xiaomi
