# Руководство по установке Armada OS на Xiaomi Pad 5 (`nabu`)

**[English](INSTALL_EN.md) | [Русский](INSTALL_RU.md)**

Это пошаговая инструкция по установке **Armada OS** (SteamOS-подобный ARM64 Linux: **Gamescope + Steam Big Picture + FEX-Emu + Proton ARM64 + Mesa Turnip + KDE Plasma**) на **Xiaomi Pad 5 (`nabu`, 128 ГБ / 256 ГБ)** в режимах:
- **Dual-Boot** (**Armada OS + любой Android**) — с выбором точного объёма памяти в ГБ;
- **Triple-Boot** (**Armada OS + Windows 11 + любой Android**) — с автоматическим сохранением загрузчика Windows;
- **Single-Boot** (**только Armada OS на 100% накопителя** — `~110 ГБ` / `~238 ГБ`, без Android).

> **Универсальная совместимость с Android:** установщик работает с **любой Android-прошивкой** для `nabu` — **MIUI 12.5 / 13 / 14, HyperOS 1 / 2 / 3, LineageOS, crDroid, PixelOS, Evolution X, ArrowOS, Paranoid Android** (стоковые и кастомные ядра), автоматически определяет активный **A/B-слот (`_a` или `_b`)**, сохраняет `vendor_boot` и работает **даже без root в Android** (напрямую из TWRP / OrangeFox Recovery) либо из Android с Magisk / KernelSU / APatch.

Все оптимизации порта (ядро Linux 7.4 NabuSuper, разгон Adreno 640 до 692 МГц + 8.37 ГБ/с DDR, SQE `0x016ee207`, быстрая зарядка 33 Вт PD/PPS, 2.6×–4.2× ускорение композитора Gamescope, изоляция Big+Prime `4–7` / LITTLE `0–3`, FEX `Multiblock=1`, фикс Wi-Fi `+12 дБм` и прошивка Bluetooth 2024 + задержка геймпада `10–11 мс`, Iris V4L2 VA-API, QDSP6 Hi-Res аудио + LDAC HQ, рабочий RTC `/dev/rtc0`) **уже вшиты в образ и работают сразу из коробки**.

---

## Что понадобится

1. **Xiaomi Pad 5 (`nabu`)** (128 ГБ или 256 ГБ) с **разблокированным загрузчиком** (Unlocked Bootloader).
2. **Один из вариантов доступа к планшету:**
   - **Через TWRP / OrangeFox Recovery** *(рекомендуется — НЕ нужен root в Android, сразу доступен мастер выбора объёма разделов!)*: например [Hybrid TWRP для nabu](https://github.com/Kumar-Jy/twrp_device_xiaomi_nabu/releases/tag/mod-hybrid) или OrangeFox (`fastboot boot twrp.img`).
   - **Либо из загруженного Android** (если разделы `esp` + `linux`/`win` уже созданы ранее): включённая *Отладка по USB* + root (**Magisk**, **KernelSU** или **APatch**).
3. Качественный кабель USB-C и ПК на **Windows 10/11**, **macOS** или **Linux** (~15 ГБ свободного места на диске ПК для временной распаковки образа).
4. Инструменты `adb`, `fastboot` и `zstd`:
   - **Windows (PowerShell):**
     ```powershell
     winget install Google.PlatformTools Facebook.zstd
     ```
     *(Альтернатива: скачать [Google Platform Tools](https://developer.android.com/tools/releases/platform-tools) и [zstd для Windows](https://github.com/facebook/zstd/releases) и положить в папку `platform-tools\` рядом со скриптами.)*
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

## Шаг 0. Скачайте релиз

Перейдите на страницу **[Releases](https://github.com/Tsifrokayf/armada-nabu/releases/latest)** и скачайте **все файлы в одну папку** (например `armada-nabu-install/`):

| Файл | Назначение |
|---|---|
| `armada-nabu-rootfs.img.zst.part.aa`, `.ab`, `.ac` | Сжатый Android-sparse образ системы Armada OS (4.3 ГБ в сжатом виде → 9.7 ГБ sparse / 11.16 ГБ ext4 с авторасширением на весь выделенный вами раздел `linux`) |
| `armada-nabu-dualboot-efi.tar.gz` | Загрузчик **rEFInd**, объединённое ядро **UKI** (`armada-nabu.efi`), загрузчик Android (`AndroidBootPkg.efi`) и патчер **DBKP** (+ чистый `uefi.img` для Single-Boot) |
| `armada-nabu.efi` | Отдельный файл ядра UKI для быстрых обновлений ядра (`--update-kernel`) без потери игр |
| `armada-nabu-installer-tools.zip` *(или отдельные `flash-dualboot.sh`, `flash-dualboot.ps1`, `flash-dualboot.bat`)* | Установщики, интерактивный мастер разметки памяти (с выбором ГБ), обновление ядра и откат для Windows, macOS и Linux |
| `SHA256SUMS.txt` | Контрольные суммы SHA-256 (проверяются установщиком автоматически) |

Если скачивали `armada-nabu-installer-tools.zip` — распакуйте его в ту же папку рядом с `.part.*`, `.tar.gz` и `SHA256SUMS.txt`.

---

## Шаг 1. Разметка памяти и выбор занимаемого объёма

> [!IMPORTANT]
> Перед разметкой **обязательно сохраните резервную копию важных данных** из Android!

Выберите ваш сценарий:

### Сценарий A — на планшете УЖЕ есть разделы `esp` и `linux` (или `win`)
Если у вас уже стоял Dual-Boot (Windows / Ubuntu / Fedora / Arch), **размечать заново не нужно!**
- Ваши данные Android (`userdata`) и `vendor_boot` не пострадают.
- Если на планшете уже есть **и `win` (Windows), и `linux`**, установщик сохранит Windows (включая `EFI/Microsoft`) и автоматически настроит **Triple-Boot (Armada OS + Android + Windows)**!
- Если есть только `win` (без `linux`), установщик переименует `win` → `linux` и поставит Armada OS рядом с Android.
- Проверить текущие разделы и активный слот (`_a`/`_b`) без изменений:
  - **macOS / Linux:** `./flash-dualboot.sh --check`
  - **Windows:** `flash-dualboot.bat` → пункт **`[5]`**.
- Если `esp=1` и `linux=1` (или `win=1`) — переходите сразу к **Шагу 2**.

### Сценарий B — чистый планшет (хотите выбрать точный объём памяти под Armada OS)
В наших установщиках встроен **интерактивный мастер разметки памяти** (по образцу `Hybrid TWRP` от Kumar-Jy, но запускается прямо с ПК и автоматически считывает точную границу `sda30` на моделях **128 ГБ** и **256 ГБ**):

> [!CAUTION]
> Создание новых разделов пересоздаёт `userdata` и **стирает пользовательские данные Android** (приложения и файлы во внутренней памяти). Системные разделы самой Android-прошивки (`sda1..sda30`) не затрагиваются.

1. Переведите планшет в `fastboot` (**Громкость Вниз + Питание**) и временно загрузите **TWRP** или **OrangeFox** (например [Hybrid TWRP](https://github.com/Kumar-Jy/twrp_device_xiaomi_nabu/releases/tag/mod-hybrid)):
   ```bash
   fastboot boot twrp-nabu.img
   ```
2. Запустите мастер разметки с ПК:
   - **Windows:** `flash-dualboot.bat` → пункт **`[2]`** *(или `.\flash-dualboot.ps1 -Partition`)*
   - **macOS / Linux:** `./flash-dualboot.sh --partition`
3. Выберите схему и введите **желаемый размер в ГБ**:
   - **`[1] Dual-Boot (Android + Armada OS)`** — введите размер раздела Armada OS (от `25 ГБ` до `max`, например `55 ГБ` на 128 ГБ или `120 ГБ` на 256 ГБ); весь остаток отдаётся под Android (`userdata`).
   - **`[2] Triple-Boot (Android + Windows + Armada OS)`** — введите отдельно объём для Windows (`≥30 ГБ`) и для Armada OS (`≥25 ГБ`); остаток — под Android.
   - **`[3] Single-Boot (только Armada OS)`** — весь накопитель (`~110 ГБ` / `~238 ГБ`) целиком под Armada OS без Android.
4. Мастер покажет точную таблицу разделов, сохранит бэкап старой GPT (`sda_gpt_pre_partition.bak`), разметит и отформатирует разделы (`esp` 512 МБ FAT32, `linux` ext4, `userdata` f2fs/ext4).
5. **Перезагрузите Recovery** (*Reboot → Recovery* в TWRP), чтобы ядро перечитало новые разделы, и переходите сразу к **Шагу 2** (можно устанавливать прямо из TWRP, даже не загружаясь в Android!).

*(Альтернатива: если вы используете [Hybrid TWRP](https://github.com/Kumar-Jy/twrp_device_xiaomi_nabu/releases/tag/mod-hybrid), команду `partition` можно запустить и прямо в терминале TWRP на экране планшета: **Advanced → Terminal → `partition`**.)*

---

## Шаг 2. Автоматическая установка Armada OS

Подключите планшет к ПК (планшет может быть загружен **в TWRP / OrangeFox Recovery** — *root в Android не нужен* — либо **в любой Android с root** и Отладкой по USB).

### Dual-Boot / Triple-Boot (Armada OS рядом с вашим Android)
- **Windows 10/11:** запустите **`flash-dualboot.bat`** → пункт **`[1]`** *(или `.\flash-dualboot.ps1 -ArtDir .`)*.
- **macOS / Linux:**
  ```bash
  chmod +x flash-dualboot.sh
  ./flash-dualboot.sh .
  ```
  *(При нескольких устройствах укажите серийник: `DEVICE_SERIAL=<id> ./flash-dualboot.sh .`)*

Установщик автоматически:
1. Проверит `SHA256SUMS.txt`, склеит и распакует `armada-nabu-rootfs.img.zst.part.*`.
2. Определит активный A/B-слот (**`boot_a`** или **`boot_b`**) и сохранит резервную копию `boot_a/b.img`, `vendor_boot_a/b.img`, `esp.img` и `sda_gpt.bak` в `~/Downloads/nabu_armada_backup` (на Windows — `%USERPROFILE%\Downloads\nabu_armada_backup`).
3. Установит **rEFInd + `armada-nabu.efi` + `AndroidBootPkg.efi`** на `esp` (сохраняя Windows при наличии → автоматический Triple-Boot!).
4. Проверит `boot` (`verify_boot`) и пропатчит ваш текущий Android-kernel загрузчиком **DBKP** (не трогая `vendor_boot` и `userdata` — совместимо с MIUI, HyperOS, LineageOS, crDroid, PixelOS и любыми AOSP/кастом-ядрами).
5. Переведёт планшет в `fastboot`, проверит, что `linux` достаточно большой, прошьёт `linux` + `boot` и перезагрузит в меню **rEFInd**.

### Single-Boot (только Armada OS на 100% памяти, без Android)
Если в Шаге 1 вы выбрали схему `[3] Single-Boot`:
- **Windows:** `flash-dualboot.bat` → пункт **`[3]`** *(или `.\flash-dualboot.ps1 -SingleBoot -ArtDir .`)*.
- **macOS / Linux:** `./flash-dualboot.sh --single-boot .`

---

## Шаг 3. Первый запуск и настройка Armada OS

1. **Меню загрузки rEFInd:**
   - Альбомное сенсорное меню (таймер 10 сек, по умолчанию выбрана **Armada OS**).
   - Пункты: **`Armada OS`**, **`Android`** *(и **`Windows`**, если установлен)*. Выбор тачем или кнопками громкости + питание.
2. **Автонастройка при первом старте:**
   - Файловая система `ext4` на `linux` автоматически расширяется на **весь выделенный вами объём** (`x-systemd.growfs`).
   - Сервис **`armada-nabu-wifi-bdf`** один раз считает заводские разделы `modem` и `bluetooth` вашего планшета и установит родную калибровку Wi-Fi Xiaomi Pad 5 (`bd_k82g.bin` → `+12 дБм` / `23 dBm` TX) + свежую прошивку Bluetooth 2024 года (`BTFM.CHE.3.2.1-00244` + `crnv32.bin`). Для применения Wi-Fi BDF сделайте одну перезагрузку после первого входа.
3. **Steam Game Mode и рекомендуемые настройки:**
   - Войдите в Wi-Fi и Steam.
   - Правое быстрое меню **QAM** (`•••` / **Guide + A** на геймпаде):
     - Частота экрана: **`120 Гц`** (или `60 Гц` для автономности);
     - Фильтр масштабирования: **`ЛИНЕЙН.`** (`2.68 мс/кадр`) или **`РЕЗК.`** (**AMD FSR 1.0**, с нашим Vulkan-слоем всего `5.59 мс/кадр` — ускорен в 2.7× с сохранением оригинальных цветов!);
     - Профиль Armada: **`Balanced`** (работает на полных `1.79 / 2.42 / 2.96 ГГц` с авто-бустом в играх) или **`Performance`**.
   - **Встроенные Decky-плагины (в правом меню `•••` → иконка розетки Decky):**
     - **Наэкранный геймпад v4 (`Armada Touch Controls`)** — интерактивный визуальный редактор на экране, раскладки **Steam Deck** (с двумя тачпадами + L4/L5/R4/R5), **Гибрид Шутер** (левый стик + правый тач-обзор), **FlatOut**, личные профили по играм, онлайн-база раскладок сообщества по играм и Steam-нику автора, автоскрытие при подключении BT/USB-геймпада.
     - **Питание и Температуры (`Nabu Power`)** — обходная зарядка (Bypass), авто-обход в играх, лимит заряда `55–100%` и ручные термолимиты GPU/CPU.
   - **Горячие клавиши геймпада:** `Guide / Home` — меню Steam; `Guide + A` — быстрое меню QAM; `Guide + X` — экранная клавиатура.
   - **Режим ПК (KDE Plasma):** *Питание → Переключиться на рабочий стол* (автоповорот на 4 стороны + стилус работают автоматически).
4. **Доступ по SSH через USB-C и утилиты диагностики:**
   ```bash
   # Узнайте имя USB-интерфейса (en10 на macOS, usb0 на Linux)
   ssh armada@fe80::50:f2ff:fe00:2%en10
   ```
   - Логин / пароль по умолчанию: **`armada`** / **`armada`** *(рекомендуется сменить через `passwd`)*.
   - Обновление системы на месте: `sudo armada-nabu-update`
   - Управление обходной зарядкой и термолимитами из консоли: `nabu-bypass status` / `nabu-bypass on` / `nabu-bypass thermal 82 85`
   - Мониторинг производительности: `armada-nabu-perf-status`
   - Мониторинг быстрой зарядки 33 Вт: `armada-nabu-charge-status`

---

## Шаг 4. Обновление Armada OS (без переустановки) и откат на чистый Android

### Полное обновление на месте (ядро + Decky-плагины + MangoHud + конфиги; игры и `/home` сохраняются)
Для тех, у кого уже установлена старая версия Armada OS — откройте **Konsole** в режиме ПК или подключитесь по **SSH** и выполните:
```bash
# Онлайн-обновление с GitHub (подходит для любых старых сборок):
curl -fsSL https://raw.githubusercontent.com/Tsifrokayf/armada-nabu/main/scripts/update-armada-nabu.sh | sudo bash

# Встроенная команда (начиная с текущего релиза):
sudo armada-nabu-update

# Офлайн-обновление из скачанного armada-nabu-update.tar.gz:
sudo armada-nabu-update /path/to/armada-nabu-update.tar.gz
```
Обновлятор автоматически проверит SHA-256, сделает бэкап текущего `armada-nabu.efi` в `armada-nabu.efi.pre-update`, обновит ядро, пересоберёт UKI, установит оба Decky-плагина с сохранением ваших настроек и попросит перезагрузить планшет (`sudo reboot`).

### Быстрое обновление только ядра UKI с ПК (игры и настройки Steam сохраняются)
- **macOS / Linux:** `./flash-dualboot.sh --update-kernel ./armada-nabu.efi`
- **Windows:** `flash-dualboot.bat` → пункт **`[4]`**
- *(Либо внутри Armada OS: `sudo cp armada-nabu.efi /boot/efi/EFI/armada/armada-nabu.efi && sync && sudo reboot`)*

### Полный откат обратно на чистый Android
Переведите планшет в **Fastboot** (**Громкость Вниз + Питание**) и выполните:
- **macOS / Linux:** `./flash-dualboot.sh --restore ~/Downloads/nabu_armada_backup`
- **Windows:** `flash-dualboot.bat` → пункт **`[6]`**

Скрипт автоматически восстановит ваш оригинальный `boot_a`/`boot_b` и `esp.img`.

---

## Решение частых проблем

- **Windows не видит планшет в `fastboot`:** *Диспетчер устройств* → устройство `Android` с восклицательным знаком → *Обновить драйвер* → **Google USB Driver** (*Android Bootloader Interface*).
- **После OTA-обновления Android пропало меню rEFInd:** обновление Android перезаписало `boot` (и могло сменить активный слот `_a ↔ _b`). Просто запустите установщик заново или прошейте `boot` после повторного патча DBKP — ваши игры на `linux` не пропадут (для обновления только загрузчика без перепрошивки `linux` см. `armada-nabu-dualboot-efi.tar.gz`).
- **На AOSP / LineageOS после переразметки Android не загружается в первый раз:** зайдите в TWRP → *Wipe → Format Data* (введите `yes`), чтобы Android пересоздал ключи шифрования FBE под новый размер `userdata`.
- **Быстрая зарядка 33 Вт:** поддерживается со штатным ЗУ Xiaomi 33W и любыми USB-PD PPS блоками (5–11 В / 3 А); обычные блоки также заряжают быстрее стока благодаря поднятому лимиту PMIC FCC до `3.0 А`.
