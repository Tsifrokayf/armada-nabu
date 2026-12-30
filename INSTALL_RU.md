# Руководство по установке Armada OS (Dual-Boot) на Xiaomi Pad 5 (`nabu`)

Это пошаговая инструкция по установке **Armada OS** (SteamOS-подобный ARM64 Linux: **Gamescope + Steam Big Picture + FEX-Emu + Proton ARM64 + Mesa Turnip + KDE Plasma**) на **Xiaomi Pad 5 (`nabu`)** рядом с **HyperOS / Android** через сенсорное меню загрузки **rEFInd + DBKP**.

Все оптимизации порта (ядро Linux 7.4 NabuSuper, разгон Adreno 640 до 692 МГц + 8.37 ГБ/с DDR, SQE `0x016ee207`, быстрая зарядка 33 Вт PD/PPS, 4×–12× ускорение композитора Gamescope, изоляция Big+Prime `4–7` / LITTLE `0–3`, FEX `Multiblock=1`, фикс Wi-Fi `+12 дБм` и прошивка Bluetooth 2024 + задержка геймпада `10–11 мс`, Iris V4L2 VA-API, QDSP6 Hi-Res аудио + LDAC HQ, рабочий RTC `/dev/rtc0`) **уже вшиты в образ и работают сразу из коробки**.

---

## Что понадобится

1. **Xiaomi Pad 5 (`nabu`)** (128 ГБ или 256 ГБ) с **разблокированным загрузчиком** (Unlocked Bootloader).
2. Установленный Android / HyperOS с **root-правами** (**Magisk**, **KernelSU** или **APatch**) и включённой **Отладкой по USB** (*Настройки → Для разработчиков → Отладка по USB*).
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
| `armada-nabu-rootfs.img.zst.part.aa`, `.ab`, ... | Сжатый Android-sparse образ системы Armada OS (разбит на части ≤ 1.9 ГБ под лимит GitHub; установщик склеит и распакует автоматически) |
| `armada-nabu-dualboot-efi.tar.gz` | Загрузчик **rEFInd**, объединённое ядро **UKI** (`armada-nabu.efi`), загрузчик Android (`AndroidBootPkg.efi`) и патчер ядра **DBKP** |
| `armada-nabu.efi` | Отдельный файл ядра UKI (для быстрых обновлений ядра без перепрошивки системы) |
| `armada-nabu-installer-tools.zip` *(или отдельные `flash-dualboot.sh`, `flash-dualboot.ps1`, `flash-dualboot.bat`)* | Готовые скрипты установки, проверки, обновления ядра и отката для Windows, macOS и Linux |
| `SHA256SUMS.txt` | Контрольные суммы SHA-256 (проверяются установщиком автоматически) |

Если скачивали `armada-nabu-installer-tools.zip` — распакуйте его в ту же папку рядом с `.part.*`, `.tar.gz` и `SHA256SUMS.txt`.

---

## Шаг 1. Подготовка разделов на планшете (`esp` и `linux`)

> [!IMPORTANT]
> Перед любыми операциями с разделами **обязательно сделайте резервную копию важных данных** из Android!

Выберите ваш вариант:

### Сценарий A — на планшете УЖЕ стоял Dual-Boot (Windows / Ubuntu / Fedora)
Если на планшете уже есть разделы `esp` и `win` (или `linux`), **ничего переразмечать не нужно!**
- Ваши данные **HyperOS / Android (`userdata`, `sda31`)** и кастомный **`vendor_boot_a`** останутся полностью нетронутыми.
- Установщик сам безопасно переименует раздел `win` → `linux` (тип `8300`) и прошьёт в него Armada OS.
- Проверить наличие разделов можно без каких-либо изменений:
  - **macOS / Linux:** `./flash-dualboot.sh --check`
  - **Windows:** запустите `flash-dualboot.bat` → пункт **`[3]`**.
- Если проверка прошла (`Pre-flight PASSED`), переходите сразу к **Шагу 2**.

### Сценарий B — чистый планшет (только Android, разделов `esp` и `linux` ещё нет)
На заводском Xiaomi Pad 5 весь накопитель после `sda30` занимает один раздел `sda31` (`userdata`). Чтобы поставить Armada OS рядом с Android, нужно выделить в конце накопителя два раздела:
- **`esp`** (`512 МБ`, `FAT32`, флаг `esp`) — для rEFInd и ядра UKI (`armada-nabu.efi`);
- **`linux`** (рекомендуется **`45–65 ГБ`**, минимум `25 ГБ`, `ext4`) — для Armada OS и игр Steam.

> [!CAUTION]
> Уменьшение раздела `userdata` (`sda31`) требует его пересоздания и **стирает пользовательские данные Android** (приложения и файлы во внутренней памяти). Сохраните всё важное на ПК перед выполнением этого шага!

1. Загрузите планшет в **TWRP** или **OrangeFox Recovery** (через `fastboot boot twrp-nabu.img`) и откройте оболочку `adb shell`.
2. Убедитесь, что `userdata` отмонтирован, и посмотрите текущую таблицу разделов:
   ```bash
   umount /data /sdcard 2>/dev/null || true
   parted /dev/block/sda unit GB print
   ```
   Запомните **номер**, **Start** и **End** последнего раздела (`31`, имя `userdata`).
   - Пример для модели **128 ГБ**: `Start = 12.6GB`, `End = 121GB` → оставим под Android `~60 ГБ` (до `72.0GB`), под `linux` выделим `~48.5 ГБ` (`72.0GB` → `120.4GB`), под `esp` — `~550 МБ` (`120.4GB` → `100%`).
   - Пример для модели **256 ГБ**: оставьте под Android сколько нужно (например `12.6GB` → `150GB`), а остаток до `-550MB` отдайте под `linux` и последние `550MB` под `esp`.
3. Удалите и пересоздайте `userdata`, затем создайте `linux` и `esp` (подставьте свои границы для вашей памяти!):
   ```bash
   # Пример для 128 ГБ (замените 12.6GB / 72.0GB / 120.4GB на значения из вашего print!)
   parted /dev/block/sda rm 31
   parted /dev/block/sda mkpart userdata ext4 12.6GB 72.0GB
   parted /dev/block/sda mkpart linux ext4 72.0GB 120.4GB
   parted /dev/block/sda mkpart esp fat32 120.4GB 100%
   parted /dev/block/sda set 33 esp on
   ```
4. Отформатируйте `esp` в FAT32 и `userdata` (через *Wipe → Format Data* в TWRP, чтобы Android корректно пересоздал шифрование):
   ```bash
   mkfs.fat -F32 -s1 /dev/block/by-name/esp
   ```
5. Загрузитесь обратно в Android, пройдите базовую настройку, включите **Отладку по USB** и root (Magisk / KernelSU), и переходите к **Шагу 2**.

---

## Шаг 2. Автоматическая установка Armada OS

Подключите планшет к ПК кабелем USB-C (планшет должен быть **загружен в Android / HyperOS** с открытым экраном, чтобы при первом запуске подтвердить запрос отладки по USB и root-доступа для Shell).

### На Windows 10 / 11
1. Дважды кликните по **`flash-dualboot.bat`** и выберите пункт **`[1]`**.
   *(Или в PowerShell в папке с релизом: `.\flash-dualboot.ps1 -ArtDir .`)*
2. Установщик автоматически:
   - проверит контрольные суммы `SHA256SUMS.txt`;
   - склеит и распакует `armada-nabu-rootfs.img.zst.part.*`;
   - проверит root и наличие разделов `esp` + `linux`/`win`;
   - **сохранит полную резервную копию** `boot_a.img`, `esp.img` и таблицы разделов `sda_gpt.bak` в `%USERPROFILE%\Downloads\nabu_armada_backup\`;
   - установит **rEFInd + `armada-nabu.efi` + `AndroidBootPkg.efi`** на раздел `esp`;
   - пропатчит ваш текущий `boot_a` загрузчиком **DBKP** (сохранив ваше Android-ядро!);
   - переведёт планшет в `fastboot`, прошьёт `linux` и пропатченный `boot_a` и перезагрузит планшет в меню **rEFInd**.

### На macOS / Linux
```bash
chmod +x flash-dualboot.sh
./flash-dualboot.sh .
```
Если к ПК подключено несколько Android-устройств, укажите серийник явно:
```bash
DEVICE_SERIAL=<серийник_из_adb_devices> ./flash-dualboot.sh .
```
Резервная копия автоматически сохранится в `~/Downloads/nabu_armada_backup/`.

---

## Шаг 3. Ручная установка (если нужен полный контроль)

Если вы не хотите использовать скрипт, выполните этапы вручную (замените `<serial>` на ваш ID из `adb devices`):

1. **Склейка и распаковка образа rootfs:**
   ```bash
   cat armada-nabu-rootfs.img.zst.part.* | zstd -d -o armada-nabu-rootfs.img
   ```
2. **Бэкап `boot_a` и `esp` из Android (ADB + root):**
   ```bash
   adb -s <serial> shell "su -c 'dd if=/dev/block/by-name/boot_a of=/data/local/tmp/boot_a.img bs=4M && dd if=/dev/block/by-name/esp of=/data/local/tmp/esp.img bs=4M && chmod 644 /data/local/tmp/*.img'"
   adb -s <serial> pull /data/local/tmp/boot_a.img ./backup_boot_a.img
   adb -s <serial> pull /data/local/tmp/esp.img ./backup_esp.img
   ```
3. **Копирование rEFInd + UKI на `esp` и патч `boot_a` через DBKP** — распакуйте `armada-nabu-dualboot-efi.tar.gz`, скопируйте `EFI/*` в корень раздела `esp` и пропатчите `boot_a.img` утилитами `DBKP/magiskboot` + `DBKP/DualBootKernelPatcher` (подробнее см. этап `[3/5]` внутри `flash-dualboot.sh`).
4. **Прошивка в `fastboot`:**
   ```bash
   adb -s <serial> reboot bootloader
   fastboot -s <serial> flash linux armada-nabu-rootfs.img
   fastboot -s <serial> flash boot_a boot_a_dbkp.img
   fastboot -s <serial> reboot
   ```

---

## Шаг 4. Первый запуск и настройка Armada OS

1. **Меню Dual-Boot (rEFInd):**
   - После перезагрузки откроется альбомное меню **rEFInd** (таймер 10 секунд, по умолчанию выбрана **Armada OS**).
   - Выбирать можно **тачскрином** или кнопками громкости + питание (`Armada OS` / `HyperOS 3 (Android)`).
2. **Что произойдёт автоматически при первом старте:**
   - Раздел `linux` автоматически расширится на весь доступный объём (`x-systemd.growfs`).
   - Сервис **`armada-nabu-wifi-bdf`** один раз считает заводские разделы `modem_a` и `bluetooth_a` вашего планшета, автоматически установит родную калибровку Wi-Fi Xiaomi Pad 5 (`bd_k82g.bin` → `+12 дБм` и `23 dBm` TX) и заводскую прошивку Bluetooth 2024 года (`BTFM.CHE.3.2.1-00244` + `crnv32.bin`). Для полного применения обновлённого Wi-Fi BDF может потребоваться одна перезагрузка после первого старта.
3. **Вход в Steam и рекомендуемые настройки:**
   - Подключите Wi-Fi и войдите в аккаунт Steam.
   - Откройте правое быстрое меню **QAM** (`•••` / кнопка **Guide + A** на геймпаде или касание в верхнем правом углу):
     - Частота экрана: **`120 Гц`** (или `60 Гц` для экономии батареи);
     - Фильтр масштабирования: **`ЛИНЕЙН.`** (самый быстрый: `2.68 мс/кадр`) или **`РЕЗК.`** (**AMD FSR 1.0**, с нашим Vulkan-слоем всего `5.59 мс/кадр` — ускорен в 2.7× при 100% оригинальных цветах!);
     - Профиль производительности Armada: **`Balanced`** (работает на полных `1.79 / 2.42 / 2.96 ГГц` с авто-бустом в играх) или **`Performance`** для тяжёлых игр.
   - **Управление с геймпада:**
     - `Guide / Home` — главное меню Steam;
     - `Guide + A` — быстрое меню производительности (**QAM**);
     - `Guide + X` — экранная клавиатура.
   - **Режим рабочего стола (KDE Plasma):** *Питание → Переключиться на рабочий стол*. В KDE Plasma матрица тачскрина автоматически отключается, чтобы работала полноценная 4-сторонняя автоориентация экрана от акселерометра и стилус.
4. **Доступ по SSH по USB-C кабелю и диагностика:**
   - При подключении планшета к ПК по USB-C поднимается сетевой USB-гаджет (ECM):
     ```bash
     # macOS / Linux (узнайте имя интерфейса через `ifconfig` / `ip a`, обычно en10 или usb0)
     ssh armada@fe80::50:f2ff:fe00:2%en10
     ```
   - Логин / пароль по умолчанию: **`armada`** / **`armada`** *(рекомендуется сменить командой `passwd` после настройки)*.
   - Встроенные команды мониторинга:
     - `armada-nabu-perf-status` — частоты CPU/GPU/DDR, режим изолятора (NORMAL / GAME), назначение Prime-ядра `7`, статус Wi-Fi/BT, ZRAM и температур;
     - `armada-nabu-charge-status` — текущая мощность зарядки (Вт), напряжение/ток батареи, статус помпы LN8000 2:1 и USB-PD PPS.

---

## Шаг 5. Обновление ядра и откат на чистый Android

### Быстрое обновление только ядра (без потери игр и настроек Steam)
Если вышел новый `armada-nabu.efi`, загрузитесь в Android (ADB+root) и выполните:
- **macOS / Linux:**
  ```bash
  ./flash-dualboot.sh --update-kernel ./armada-nabu.efi
  ```
- **Windows:** запустите `flash-dualboot.bat` → пункт **`[2]`**.
- *(Либо прямо внутри Armada OS по SSH: `sudo cp armada-nabu.efi /boot/efi/EFI/armada/armada-nabu.efi && sync && sudo reboot`.)*

### Полный откат обратно на чистый Android / HyperOS 3
Переведите планшет в режим **Fastboot** (удерживайте **Громкость Вниз + Питание** при включении) и выполните:
- **macOS / Linux:**
  ```bash
  ./flash-dualboot.sh --restore ~/Downloads/nabu_armada_backup
  ```
- **Windows:** запустите `flash-dualboot.bat` → пункт **`[4]`**.

Скрипт восстановит оригинальные `boot_a.img` и `esp.img`, после чего планшет сразу будет загружаться напрямую в Android/HyperOS без rEFInd.

---

## Решение частых проблем

- **Windows не видит планшет в `fastboot`:** откройте *Диспетчер устройств* → найдите устройство `Android` с жёлтым значком → *Обновить драйвер* → выберите **Google USB Driver** (*Android Bootloader Interface*).
- **Ошибка `Required Dual-Boot partitions ('esp' and 'linux' or 'win') were NOT found`:** на вашем планшете ещё нет разделов `esp` и `linux`. Ничего не сломано — выполните **Шаг 1 (Сценарий B)**.
- **Планшет сразу грузится в Android без меню rEFInd:** возможно, обновилась прошивка Android и перезаписала `boot_a`. Заново примените `boot_a_dbkp.img` из папки бэкапа (`fastboot flash boot_a boot_a_dbkp.img`) или запустите установщик повторно.
- **Синяя / слишком медленная графика в сторонней игре через Proton:** в свойствах игры не переопределяйте переменную `tu_override_uncached_as_cache_coherent` — она должна оставаться `false` (выставляется глобально автоматически).
- **Быстрая зарядка 33 Вт:** для полной скорости используйте штатную зарядку Xiaomi 33W или любой USB-PD PPS блок (5–11 В / 3 А). Обычные блоки 5В/9В также заряжают быстрее стока за счёт поднятого лимита PMIC FCC до `3.0 А`.
