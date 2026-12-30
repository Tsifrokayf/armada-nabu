<#
.SYNOPSIS
  Armada OS Dual-Boot Installer & Maintenance Tool for Xiaomi Pad 5 (nabu) on Windows.

.DESCRIPTION
  Safely installs Armada OS alongside HyperOS 3 / Android without touching userdata (sda31)
  or vendor_boot_a. Supports SHA-256 verification, automatic part reassembly + zstd decompression,
  automatic backups of boot_a/esp/GPT, kernel-only UKI updates, and full rollback.

.EXAMPLE
  .\flash-dualboot.ps1
  .\flash-dualboot.ps1 -Serial 753ae53f -ArtDir .
  .\flash-dualboot.ps1 -UpdateKernel -EfiPath .\armada-nabu.efi
  .\flash-dualboot.ps1 -Restore "$env:USERPROFILE\Downloads\nabu_armada_backup"
#>

[CmdletBinding()]
param(
    [string]$ArtDir = $PSScriptRoot,
    [string]$Serial = $env:DEVICE_SERIAL,
    [string]$BackupDir = (Join-Path $env:USERPROFILE "Downloads\nabu_armada_backup"),
    [switch]$UpdateKernel,
    [string]$EfiPath = "",
    [string]$Restore = "",
    [switch]$Check,
    [switch]$SkipVerify
)

$ErrorActionPreference = "Stop"

function Find-Tool {
    param([string]$Name)
    $candidates = @(
        (Join-Path $PSScriptRoot "platform-tools\$Name.exe"),
        (Join-Path $PSScriptRoot "$Name.exe"),
        "C:\platform-tools\$Name.exe"
    )
    foreach ($c in $candidates) {
        if (Test-Path $c) { return $c }
    }
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

$AdbBin  = Find-Tool "adb"
$FbBin   = Find-Tool "fastboot"
$ZstdBin = Find-Tool "zstd"

function Require-AdbFastboot {
    $missing = @()
    if (-not $AdbBin) { $missing += "adb.exe" }
    if (-not $FbBin)  { $missing += "fastboot.exe" }
    if ($missing.Count -gt 0) {
        Write-Host ""
        Write-Host "ERROR: Не найдены Android Platform Tools: $($missing -join ', ')" -ForegroundColor Red
        Write-Host "  Установите через winget:" -ForegroundColor Yellow
        Write-Host "    winget install Google.PlatformTools Facebook.zstd"
        Write-Host "  Или распакуйте platform-tools в папку: $(Join-Path $PSScriptRoot 'platform-tools')"
        exit 1
    }
}

function Invoke-Adb {
    param([string[]]$AdbArgs)
    $all = @()
    if ($script:Serial) { $all += @("-s", $script:Serial) }
    $all += $AdbArgs
    & $AdbBin @all
    if ($LASTEXITCODE -ne 0) { throw "adb failed (exit $LASTEXITCODE): $($all -join ' ')" }
}

function Invoke-Fastboot {
    param([string[]]$FbArgs)
    $all = @()
    if ($script:Serial) { $all += @("-s", $script:Serial) }
    $all += $FbArgs
    & $FbBin @all
    if ($LASTEXITCODE -ne 0) { throw "fastboot failed (exit $LASTEXITCODE): $($all -join ' ')" }
}

function Resolve-AdbSerial {
    if ($script:Serial) { return }
    $lines = & $AdbBin devices
    $devs = @()
    foreach ($l in $lines) {
        if ($l -match '^(\S+)\s+device$') { $devs += $Matches[1] }
    }
    if ($devs.Count -eq 0) {
        Write-Host "ERROR: Планшет не найден по ADB. Загрузитесь в Android/HyperOS и включите Отладку по USB." -ForegroundColor Red
        exit 1
    }
    if ($devs.Count -gt 1) {
        Write-Host "ERROR: Подключено несколько устройств. Укажите нужное через -Serial <ID>:" -ForegroundColor Red
        $devs | ForEach-Object { Write-Host "  - $_" }
        exit 1
    }
    $script:Serial = $devs[0]
    Write-Host "==> Выбрано ADB-устройство: $($script:Serial)" -ForegroundColor Cyan
}

function Resolve-FbSerial {
    if ($script:Serial) { return }
    $lines = & $FbBin devices
    $devs = @()
    foreach ($l in $lines) {
        if ($l -match '^(\S+)\s+fastboot$') { $devs += $Matches[1] }
    }
    if ($devs.Count -eq 0) {
        Write-Host "ERROR: Планшет не найден в режиме fastboot." -ForegroundColor Red
        exit 1
    }
    if ($devs.Count -gt 1) {
        Write-Host "ERROR: Подключено несколько устройств в fastboot. Укажите нужное через -Serial <ID>:" -ForegroundColor Red
        $devs | ForEach-Object { Write-Host "  - $_" }
        exit 1
    }
    $script:Serial = $devs[0]
    Write-Host "==> Выбрано fastboot-устройство: $($script:Serial)" -ForegroundColor Cyan
}

function Verify-Checksums {
    param([string]$Dir)
    $sums = Join-Path $Dir "SHA256SUMS.txt"
    if ($SkipVerify -or -not (Test-Path $sums)) { return }
    Write-Host "==> Проверка контрольных сумм SHA-256..." -ForegroundColor Cyan
    $checked = 0
    foreach ($line in Get-Content $sums) {
        $trim = $line.Trim()
        if (-not $trim -or $trim.StartsWith("#")) { continue }
        if ($trim -match '^([0-9a-fA-F]{64})\s+\*?(.+)$') {
            $expected = $Matches[1].ToLowerInvariant()
            $rel = $Matches[2].Trim()
            $full = Join-Path $Dir $rel
            if (Test-Path $full) {
                $actual = (Get-FileHash -Algorithm SHA256 -Path $full).Hash.ToLowerInvariant()
                if ($actual -ne $expected) {
                    Write-Host "ERROR: Контрольная сумма не совпадает для $rel!" -ForegroundColor Red
                    Write-Host "  Ожидалось: $expected"
                    Write-Host "  Получено : $actual"
                    Write-Host "  Перекачайте повреждённый файл перед прошивкой." -ForegroundColor Yellow
                    exit 1
                }
                Write-Host "    OK: $rel" -ForegroundColor Green
                $checked++
            }
        }
    }
    if ($checked -gt 0) { Write-Host "    Проверено файлов: $checked" }
}

function Test-TabletPreflight {
    Write-Host "==> Проверка планшета ($($script:Serial)): root и разделы..." -ForegroundColor Cyan
    $uid = (& $AdbBin -s $script:Serial shell "su -c 'id -u'" 2>$null | Out-String).Trim()
    if ($uid -ne "0") {
        Write-Host "ERROR: Нет root-доступа (su) через ADB. Разрешите доступ для Shell в Magisk/KernelSU/APatch." -ForegroundColor Red
        exit 1
    }
    $devProp = (& $AdbBin -s $script:Serial shell "getprop ro.product.device" 2>$null | Out-String).Trim()
    Write-Host "    Устройство : $devProp (serial $($script:Serial))"
    if ($devProp -and $devProp -ne "nabu") {
        $ans = Read-Host "WARNING: ro.product.device='$devProp' (ожидалось 'nabu'). Продолжить? [y/N]"
        if ($ans -notmatch '^[Yy]$') { exit 1 }
    }

    $partInfo = (& $AdbBin -s $script:Serial shell "su -c 'has_esp=0; has_linux=0; has_win=0; has_boot=0; [ -b /dev/block/by-name/esp ] && has_esp=1; [ -b /dev/block/by-name/linux ] && has_linux=1; [ -b /dev/block/by-name/win ] && has_win=1; [ -b /dev/block/by-name/boot_a ] && has_boot=1; echo esp=`$has_esp linux=`$has_linux win=`$has_win boot_a=`$has_boot'" | Out-String).Trim()
    Write-Host "    Разделы    : $partInfo"
    if ($partInfo -notmatch "boot_a=1") {
        Write-Host "ERROR: Раздел boot_a не найден!" -ForegroundColor Red
        exit 1
    }
    if (($partInfo -notmatch "esp=1") -or (($partInfo -notmatch "linux=1") -and ($partInfo -notmatch "win=1"))) {
        Write-Host ""
        Write-Host "ERROR: На планшете не найдены разделы Dual-Boot ('esp' и 'linux' или 'win')!" -ForegroundColor Red
        Write-Host "  Ничего на планшете не изменено." -ForegroundColor Yellow
        Write-Host "  Сначала создайте разделы esp (512 МБ FAT32) и linux (45-60 ГБ ext4) в TWRP/OrangeFox."
        Write-Host "  Подробная инструкция: INSTALL_RU.md (Шаг 1, Сценарий B)."
        exit 1
    }
    Write-Host "    Проверка пройдена! Данные HyperOS/Android (userdata sda31) затронуты не будут." -ForegroundColor Green
}

# ---- Mode: Restore ----
if ($Restore) {
    Require-AdbFastboot
    $bootBk = Join-Path $Restore "boot_a.img"
    $espBk  = Join-Path $Restore "esp.img"
    if (-not (Test-Path $bootBk)) { throw "Не найден файл: $bootBk" }
    if (-not (Test-Path $espBk))  { throw "Не найден файл: $espBk" }
    Resolve-FbSerial
    Write-Host "==> Восстановление boot_a и esp из $Restore..." -ForegroundColor Cyan
    Invoke-Fastboot @("flash", "boot_a", $bootBk)
    Invoke-Fastboot @("flash", "esp", $espBk)
    Write-Host "==> Восстановлено! Перезагрузка в Android/HyperOS..." -ForegroundColor Green
    Invoke-Fastboot @("reboot")
    exit 0
}

# ---- Mode: Check ----
if ($Check) {
    Require-AdbFastboot
    Write-Host "adb      : $AdbBin"
    Write-Host "fastboot : $FbBin"
    Write-Host "zstd     : $(if ($ZstdBin) { $ZstdBin } else { 'НЕ НАЙДЕН' })"
    Resolve-AdbSerial
    Test-TabletPreflight
    exit 0
}

# ---- Mode: UpdateKernel ----
if ($UpdateKernel) {
    if (-not $EfiPath) { $EfiPath = Join-Path $ArtDir "armada-nabu.efi" }
    if (-not (Test-Path $EfiPath)) { throw "Не найден файл UKI: $EfiPath" }
    Require-AdbFastboot
    Resolve-AdbSerial
    Test-TabletPreflight
    Write-Host "==> Обновление /EFI/armada/armada-nabu.efi на ESP (игры и rootfs сохраняются)..." -ForegroundColor Cyan
    Invoke-Adb @("push", $EfiPath, "/data/local/tmp/armada-nabu.efi")
    $updCmd = "su -c 'set -e; mkdir -p /data/local/tmp/esp_upd; umount -lf /dev/block/by-name/esp 2>/dev/null || true; mount /dev/block/by-name/esp /data/local/tmp/esp_upd; mkdir -p /data/local/tmp/esp_upd/EFI/armada; cp -f /data/local/tmp/armada-nabu.efi /data/local/tmp/esp_upd/EFI/armada/armada-nabu.efi; sync; ls -lh /data/local/tmp/esp_upd/EFI/armada/armada-nabu.efi; umount /data/local/tmp/esp_upd; rm -rf /data/local/tmp/esp_upd /data/local/tmp/armada-nabu.efi'"
    Invoke-Adb @("shell", $updCmd)
    Write-Host "==> Ядро UKI успешно обновлено! Перезагрузите планшет и выберите Armada OS в rEFInd." -ForegroundColor Green
    exit 0
}

# ---- Mode: Full Dual-Boot Install ----
Require-AdbFastboot
$RootfsPath = Join-Path $ArtDir "armada-nabu-rootfs.img"
$EfiTarPath = Join-Path $ArtDir "armada-nabu-dualboot-efi.tar.gz"

Verify-Checksums -Dir $ArtDir

$parts = Get-ChildItem -Path $ArtDir -Filter "armada-nabu-rootfs.img.zst.part.*" -ErrorAction SilentlyContinue | Sort-Object Name
$singleZst = Join-Path $ArtDir "armada-nabu-rootfs.img.zst"

if (-not (Test-Path $RootfsPath) -and ($parts.Count -gt 0 -or (Test-Path $singleZst))) {
    if (-not $ZstdBin) {
        Write-Host "ERROR: Для распаковки rootfs требуется zstd.exe." -ForegroundColor Red
        Write-Host "  Установите: winget install Facebook.zstd" -ForegroundColor Yellow
        Write-Host "  Или положите zstd.exe в папку: $PSScriptRoot"
        exit 1
    }
    if ($parts.Count -gt 0) {
        $joinedZst = Join-Path $ArtDir "armada-nabu-rootfs.img.zst"
        Write-Host "==> Склейка $($parts.Count) частей образа rootfs..." -ForegroundColor Cyan
        $outStream = [System.IO.File]::Create($joinedZst)
        try {
            $buf = New-Object byte[] (4MB)
            foreach ($p in $parts) {
                Write-Host "    + $($p.Name)"
                $inStream = [System.IO.File]::OpenRead($p.FullName)
                try {
                    while (($n = $inStream.Read($buf, 0, $buf.Length)) -gt 0) {
                        $outStream.Write($buf, 0, $n)
                    }
                } finally { $inStream.Dispose() }
            }
        } finally { $outStream.Dispose() }
        Write-Host "==> Распаковка zstd -> armada-nabu-rootfs.img (нужно ~10 ГБ на диске)..." -ForegroundColor Cyan
        & $ZstdBin -d -f $joinedZst -o $RootfsPath
        if ($LASTEXITCODE -ne 0) { throw "zstd decompression failed" }
        Remove-Item -Force $joinedZst -ErrorAction SilentlyContinue
    } else {
        Write-Host "==> Распаковка armada-nabu-rootfs.img.zst..." -ForegroundColor Cyan
        & $ZstdBin -d -f $singleZst -o $RootfsPath
        if ($LASTEXITCODE -ne 0) { throw "zstd decompression failed" }
    }
}

if (-not (Test-Path $RootfsPath)) { throw "Не найден $RootfsPath (или armada-nabu-rootfs.img.zst.part.*)" }
if (-not (Test-Path $EfiTarPath)) { throw "Не найден $EfiTarPath" }

Resolve-AdbSerial
Test-TabletPreflight

Write-Host "==> [1/5] Резервное копирование boot_a, esp и GPT в $BackupDir" -ForegroundColor Cyan
New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
$bkCmd = "su -c 'set -e; mkdir -p /data/local/tmp/armada_inst; chmod 777 /data/local/tmp/armada_inst; if [ ! -f /data/local/tmp/armada_inst/boot_a.orig.img ]; then dd if=/dev/block/by-name/boot_a of=/data/local/tmp/armada_inst/boot_a.orig.img bs=4M 2>/dev/null; fi; dd if=/dev/block/by-name/esp of=/data/local/tmp/armada_inst/esp.orig.img bs=4M 2>/dev/null; sgdisk --backup=/data/local/tmp/armada_inst/sda_gpt.bak /dev/block/sda 2>/dev/null || true; chmod 644 /data/local/tmp/armada_inst/*'"
Invoke-Adb @("shell", $bkCmd)

$bkBoot = Join-Path $BackupDir "boot_a.img"
$bkEsp  = Join-Path $BackupDir "esp.img"
$bkGpt  = Join-Path $BackupDir "sda_gpt.bak"
if (-not (Test-Path $bkBoot)) { Invoke-Adb @("pull", "/data/local/tmp/armada_inst/boot_a.orig.img", $bkBoot) }
if (-not (Test-Path $bkEsp))  { Invoke-Adb @("pull", "/data/local/tmp/armada_inst/esp.orig.img", $bkEsp) }
& $AdbBin -s $script:Serial pull /data/local/tmp/armada_inst/sda_gpt.bak $bkGpt 2>$null | Out-Null

Write-Host "==> [2/5] Отправка пакета rEFInd + UKI + DBKP на планшет" -ForegroundColor Cyan
Invoke-Adb @("push", $EfiTarPath, "/data/local/tmp/armada_inst/efi_dbkp.tar.gz")

Write-Host "==> [3/5] Установка rEFInd на ESP, переименование win->linux и патч boot_a через DBKP" -ForegroundColor Cyan
$remoteScript = @'
set -e
cd /data/local/tmp/armada_inst
rm -rf unpacked esp_mnt
mkdir -p unpacked esp_mnt
tar -xzf efi_dbkp.tar.gz -C unpacked

umount -lf /dev/block/by-name/esp 2>/dev/null || true
mount /dev/block/by-name/esp esp_mnt
rm -rf esp_mnt/EFI/BOOT esp_mnt/EFI/Boot esp_mnt/EFI/armada esp_mnt/EFI/android esp_mnt/EFI/Microsoft
mkdir -p esp_mnt/EFI
cp -rf unpacked/EFI/. esp_mnt/EFI/
sync
umount esp_mnt

if [ -b /dev/block/by-name/win ] && [ ! -b /dev/block/by-name/linux ]; then
  WIN_DEV="$(readlink -f /dev/block/by-name/win)"
  WIN_PART="${WIN_DEV#/dev/block/sda}"
  if [ -n "$WIN_PART" ]; then
    sgdisk --change-name="${WIN_PART}:linux" --typecode="${WIN_PART}:8300" /dev/block/sda
    partprobe /dev/block/sda 2>/dev/null || blockdev --rereadpt /dev/block/sda 2>/dev/null || true
  fi
fi

cd unpacked/DBKP
chmod 755 magiskboot DualBootKernelPatcher
cp /data/local/tmp/armada_inst/boot_a.orig.img boot.img
./magiskboot unpack -h boot.img
./DualBootKernelPatcher kernel SM8150_EFI.fd patchedKernel DualBoot.Sm8150.cfg ShellCode.NabuPStore.bin
FD_SIZE=$(stat -c %s SM8150_EFI.fd)
if ! tail -c "$FD_SIZE" patchedKernel | cmp -s - SM8150_EFI.fd; then
  set -- $(od -An -tu4 -j32 -N24 kernel)
  if [ "$#" -eq 6 ] && [ "$1:$2:$3:$4:$6" = "2680160256:0:$FD_SIZE:0:0" ] && [ "$5" -gt 0 ]; then
    head -c "$5" patchedKernel > kernel.new
    cat SM8150_EFI.fd >> kernel.new
    mv -f kernel.new patchedKernel
  fi
fi
mv -f patchedKernel kernel
./magiskboot repack boot.img
test -s new-boot.img
cp -f new-boot.img /data/local/tmp/armada_inst/boot_a_dbkp.img
chmod 644 /data/local/tmp/armada_inst/boot_a_dbkp.img
'@ -replace "`r`n", "`n"

$tmpLocalScript = Join-Path $env:TEMP "armada_nabu_stage.sh"
[System.IO.File]::WriteAllText($tmpLocalScript, $remoteScript, (New-Object System.Text.UTF8Encoding($false)))
Invoke-Adb @("push", $tmpLocalScript, "/data/local/tmp/armada_inst/stage.sh")
Remove-Item -Force $tmpLocalScript -ErrorAction SilentlyContinue
Invoke-Adb @("shell", "su -c 'sh /data/local/tmp/armada_inst/stage.sh'")

$bkDbkp = Join-Path $BackupDir "boot_a_dbkp.img"
Invoke-Adb @("pull", "/data/local/tmp/armada_inst/boot_a_dbkp.img", $bkDbkp)
Invoke-Adb @("shell", "su -c 'rm -rf /data/local/tmp/armada_inst'")

Write-Host "==> [4/5] Перезагрузка в fastboot и прошивка Armada OS (linux) + DBKP (boot_a)" -ForegroundColor Cyan
Invoke-Adb @("reboot", "bootloader")

$foundFb = $false
for ($i = 0; $i -lt 45; $i++) {
    $fbOut = (& $FbBin devices | Out-String)
    if ($fbOut -match [regex]::Escape($script:Serial)) {
        $foundFb = $true
        break
    }
    Start-Sleep -Seconds 1
}
if (-not $foundFb) {
    Write-Host "ERROR: Планшет ($($script:Serial)) не появился в fastboot за 45 сек." -ForegroundColor Red
    Write-Host "  Если Windows не установила драйвер fastboot — поставьте Google USB Driver и выполните:" -ForegroundColor Yellow
    Write-Host "    fastboot -s $($script:Serial) flash linux `"$RootfsPath`""
    Write-Host "    fastboot -s $($script:Serial) flash boot_a `"$bkDbkp`""
    Write-Host "    fastboot -s $($script:Serial) reboot"
    exit 1
}

Invoke-Fastboot @("flash", "linux", $RootfsPath)
Invoke-Fastboot @("flash", "boot_a", $bkDbkp)

Write-Host "==> [5/5] Готово! Перезагружаем планшет в меню rEFInd (Armada OS / HyperOS 3)!" -ForegroundColor Green
Invoke-Fastboot @("reboot")
