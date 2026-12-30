<#
.SYNOPSIS
  Armada OS Multi-Boot Installer & Partition Wizard for Xiaomi Pad 5 (nabu) on Windows.

.DESCRIPTION
  Compatible with ANY Android ROM (MIUI 12.5-14, HyperOS 1-3, LineageOS, crDroid, PixelOS,
  Evolution X, ArrowOS, stock & custom kernels, slots _a and _b).
  Supports:
    - Interactive disk partitioning in TWRP/OrangeFox (choose exact GB for Armada OS / Windows / Android,
      or 100% disk Single-Boot; works automatically on 128 GB & 256 GB models)
    - Dual-Boot & automatic Triple-Boot (preserves Android userdata, vendor_boot, and Windows EFI)
    - Works with rooted Android (Magisk/KernelSU/APatch) OR unrooted Android via TWRP/OrangeFox
    - Fast UKI-only kernel update (-UpdateKernel) and full rollback (-Restore)

.EXAMPLE
  .\flash-dualboot.ps1 -Partition
  .\flash-dualboot.ps1 -ArtDir .
  .\flash-dualboot.ps1 -SingleBoot -ArtDir .
  .\flash-dualboot.ps1 -UpdateKernel -EfiPath .\armada-nabu.efi
  .\flash-dualboot.ps1 -Restore "$env:USERPROFILE\Downloads\nabu_armada_backup"
#>

[CmdletBinding()]
param(
    [string]$ArtDir = $PSScriptRoot,
    [string]$Serial = $env:DEVICE_SERIAL,
    [string]$BackupDir = (Join-Path $env:USERPROFILE "Downloads\nabu_armada_backup"),
    [switch]$Partition,
    [switch]$SingleBoot,
    [switch]$UpdateKernel,
    [string]$EfiPath = "",
    [string]$Restore = "",
    [switch]$Check,
    [switch]$SkipVerify
)

$ErrorActionPreference = "Stop"
$script:DirectRoot = $false
$script:ActiveSlot = "_a"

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

function Invoke-AdbRootScript {
    param([string]$ScriptBody)
    $lf = $ScriptBody -replace "`r`n", "`n"
    $tmpLocal = Join-Path $env:TEMP ("armada_nabu_" + [System.Guid]::NewGuid().ToString("N") + ".sh")
    $remotePath = if ($script:DirectRoot) { "/tmp/armada_run.sh" } else { "/data/local/tmp/armada_run.sh" }
    [System.IO.File]::WriteAllText($tmpLocal, $lf, (New-Object System.Text.UTF8Encoding($false)))
    try {
        Invoke-Adb @("push", $tmpLocal, $remotePath)
        if ($script:DirectRoot) {
            Invoke-Adb @("shell", "sh $remotePath; rc=`$?; rm -f $remotePath; exit `$rc")
        } else {
            Invoke-Adb @("shell", "su -c 'sh $remotePath'; rc=`$?; rm -f $remotePath; exit `$rc")
        }
    } finally {
        Remove-Item -Force $tmpLocal -ErrorAction SilentlyContinue
    }
}

function Invoke-AdbRootCapture {
    param([string]$Cmd)
    if ($script:DirectRoot) {
        return (& $AdbBin -s $script:Serial shell $Cmd 2>$null | Out-String).Trim()
    } else {
        return (& $AdbBin -s $script:Serial shell "su -c '$Cmd'" 2>$null | Out-String).Trim()
    }
}

function Resolve-AdbSerial {
    if ($script:Serial) { return }
    $lines = & $AdbBin devices
    $devs = @()
    foreach ($l in $lines) {
        if ($l -match '^(\S+)\s+(device|recovery)$') { $devs += $Matches[1] }
    }
    if ($devs.Count -eq 0) {
        Write-Host "ERROR: Планшет не найден по ADB (ни в Android, ни в Recovery)." -ForegroundColor Red
        Write-Host "  - В Android: включите Отладку по USB и подтвердите ПК." -ForegroundColor Yellow
        Write-Host "  - В Recovery: загрузите TWRP / OrangeFox (fastboot boot twrp.img)." -ForegroundColor Yellow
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

function Detect-RootAndSlot {
    $directUid = (& $AdbBin -s $script:Serial shell "id -u" 2>$null | Out-String).Trim()
    if ($directUid -eq "0") {
        $script:DirectRoot = $true
    } else {
        $suUid = (& $AdbBin -s $script:Serial shell "su -c 'id -u'" 2>$null | Out-String).Trim()
        if ($suUid -eq "0") {
            $script:DirectRoot = $false
        } else {
            Write-Host "ERROR: Нет root-доступа через ADB." -ForegroundColor Red
            Write-Host "  Вариант A (Android с root): разрешите Shell в Magisk / KernelSU / APatch." -ForegroundColor Yellow
            Write-Host "  Вариант B (БЕЗ root в Android): загрузите TWRP или OrangeFox (fastboot boot twrp.img) и запустите снова!" -ForegroundColor Yellow
            exit 1
        }
    }
    $slot = (& $AdbBin -s $script:Serial shell "getprop ro.boot.slot_suffix" 2>$null | Out-String).Trim()
    if ($slot -eq "_a" -or $slot -eq "_b") { $script:ActiveSlot = $slot } else { $script:ActiveSlot = "_a" }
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
    param([bool]$RequireParts = $true)
    Write-Host "==> Проверка планшета ($($script:Serial)): слот, root и разделы..." -ForegroundColor Cyan
    Detect-RootAndSlot
    $adbState = (& $AdbBin -s $script:Serial get-state 2>$null | Out-String).Trim()
    $devProp = (& $AdbBin -s $script:Serial shell "getprop ro.product.device" 2>$null | Out-String).Trim()
    if (-not $devProp) { $devProp = (& $AdbBin -s $script:Serial shell "getprop ro.product.vendor.device" 2>$null | Out-String).Trim() }
    Write-Host "    Режим ADB  : $adbState (root: $(if ($script:DirectRoot) {'напрямую uid 0'} else {'su'}))"
    Write-Host "    Устройство : $devProp (serial $($script:Serial))"
    Write-Host "    Слот A/B   : $($script:ActiveSlot) (boot$($script:ActiveSlot))"
    if ($devProp -and $devProp -ne "nabu") {
        $ans = Read-Host "WARNING: ro.product.device='$devProp' (ожидалось 'nabu'). Продолжить? [y/N]"
        if ($ans -notmatch '^[Yy]$') { exit 1 }
    }

    $slot = $script:ActiveSlot
    $partInfo = Invoke-AdbRootCapture "has_esp=0; has_linux=0; has_win=0; has_boot=0; tgb=0; [ -b /dev/block/by-name/esp ] && has_esp=1; [ -b /dev/block/by-name/linux ] && has_linux=1; [ -b /dev/block/by-name/win ] && has_win=1; [ -b /dev/block/by-name/boot$slot ] && has_boot=1; if [ `$has_linux -eq 1 ]; then tgb=`$(( `$(blockdev --getsize64 /dev/block/by-name/linux 2>/dev/null || echo 0) / 1000000000 )); elif [ `$has_win -eq 1 ]; then tgb=`$(( `$(blockdev --getsize64 /dev/block/by-name/win 2>/dev/null || echo 0) / 1000000000 )); fi; echo esp=`$has_esp linux=`$has_linux win=`$has_win boot$slot=`$has_boot target_gb=`${tgb}GB"
    Write-Host "    Разделы    : $partInfo"
    if ($partInfo -notmatch "boot$slot=1") {
        Write-Host "ERROR: Раздел boot$slot не найден!" -ForegroundColor Red
        exit 1
    }
    if ($RequireParts) {
        if (($partInfo -notmatch "esp=1") -or (($partInfo -notmatch "linux=1") -and ($partInfo -notmatch "win=1"))) {
            Write-Host ""
            Write-Host "ERROR: На планшете не найдены разделы ('esp' и 'linux' или 'win')!" -ForegroundColor Red
            Write-Host "  Ничего на планшете не изменено." -ForegroundColor Yellow
            Write-Host "  Чтобы разметить память с выбором точного объёма в ГБ (Dual-Boot, Triple-Boot или Single-Boot):"
            Write-Host "    1. Загрузите TWRP / OrangeFox (fastboot boot twrp.img)"
            Write-Host "    2. Запустите flash-dualboot.bat -> пункт [2] (или .\flash-dualboot.ps1 -Partition)"
            exit 1
        }
    }
    Write-Host "    Проверка пройдена!" -ForegroundColor Green
}

function Expand-RootfsIfNeeded {
    param([string]$Dir)
    $rootfsPath = Join-Path $Dir "armada-nabu-rootfs.img"
    $parts = Get-ChildItem -Path $Dir -Filter "armada-nabu-rootfs.img.zst.part.*" -ErrorAction SilentlyContinue | Sort-Object Name
    $singleZst = Join-Path $Dir "armada-nabu-rootfs.img.zst"

    if (-not (Test-Path $rootfsPath) -and ($parts.Count -gt 0 -or (Test-Path $singleZst))) {
        if (-not $ZstdBin) {
            Write-Host "ERROR: Для распаковки rootfs требуется zstd.exe." -ForegroundColor Red
            Write-Host "  Установите: winget install Facebook.zstd" -ForegroundColor Yellow
            exit 1
        }
        if ($parts.Count -gt 0) {
            $joinedZst = Join-Path $Dir "armada-nabu-rootfs.img.zst"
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
            & $ZstdBin -d -f $joinedZst -o $rootfsPath
            if ($LASTEXITCODE -ne 0) { throw "zstd decompression failed" }
            Remove-Item -Force $joinedZst -ErrorAction SilentlyContinue
        } else {
            Write-Host "==> Распаковка armada-nabu-rootfs.img.zst..." -ForegroundColor Cyan
            & $ZstdBin -d -f $singleZst -o $rootfsPath
            if ($LASTEXITCODE -ne 0) { throw "zstd decompression failed" }
        }
    }
    if (-not (Test-Path $rootfsPath)) { throw "Не найден $rootfsPath (или armada-nabu-rootfs.img.zst.part.*)" }
    return $rootfsPath
}

function Wait-FastbootDevice {
    for ($i = 0; $i -lt 45; $i++) {
        $fbOut = (& $FbBin devices | Out-String)
        if ($fbOut -match [regex]::Escape($script:Serial)) { return }
        Start-Sleep -Seconds 1
    }
    Write-Host "ERROR: Планшет ($($script:Serial)) не появился в fastboot за 45 сек." -ForegroundColor Red
    Write-Host "  Проверьте драйвер Google USB Driver (Android Bootloader Interface) в Диспетчере устройств." -ForegroundColor Yellow
    exit 1
}

function Test-FastbootPartFits {
    param([string]$Part)
    $out = (& $FbBin -s $script:Serial getvar "partition-size:$Part" 2>&1 | Out-String)
    if ($out -match "partition-size:${Part}:\s*0x([0-9a-fA-F]+)") {
        $bytes = [Convert]::ToInt64($Matches[1], 16)
        Write-Host ("    Fastboot check: раздел '{0}' = {1:N1} GiB" -f $Part, ($bytes / 1GB))
        if ($bytes -lt 12500000000) {
            Write-Host "ERROR: Раздел '$Part' слишком мал для Armada OS (нужно минимум 13 ГБ, рекомендуется 25+ ГБ)." -ForegroundColor Red
            exit 1
        }
    }
}

# ==============================================================================
# MODE: -Partition (Interactive partition wizard in TWRP / OrangeFox)
# ==============================================================================
if ($Partition) {
    Require-AdbFastboot
    Resolve-AdbSerial
    Detect-RootAndSlot

    $adbState = (& $AdbBin -s $script:Serial get-state 2>$null | Out-String).Trim()
    $zygote = (& $AdbBin -s $script:Serial shell "ps -A 2>/dev/null || ps" 2>$null | Out-String)
    if ($adbState -ne "recovery" -and $zygote -match "zygote") {
        Write-Host "ERROR: Разметка (-Partition) должна выполняться ТОЛЬКО в TWRP или OrangeFox Recovery!" -ForegroundColor Red
        Write-Host "  Загрузите recovery (fastboot boot twrp.img) и запустите снова." -ForegroundColor Yellow
        exit 1
    }

    Write-Host "==> Чтение геометрии накопителя Xiaomi Pad 5 ($($script:Serial))..." -ForegroundColor Cyan
    $geom = Invoke-AdbRootCapture 'command -v parted >/dev/null 2>&1 || { echo ERR=no_parted; exit 0; }; command -v sgdisk >/dev/null 2>&1 || { echo ERR=no_sgdisk; exit 0; }; max_mb=$(( $(blockdev --getsize64 /dev/block/sda) / 1000000 )); p30=$(parted -m /dev/block/sda unit MB print 2>/dev/null | awk -F: "$1==\"30\"{gsub(/MB/,\"\",$3); printf \"%d\", ($3+0.5)}"); echo MAX_MB=$max_mb P30_END=$p30'
    if ($geom -match "ERR=no_parted|ERR=no_sgdisk") {
        Write-Host "ERROR: В Recovery нет parted или sgdisk. Используйте Hybrid TWRP или OrangeFox для nabu." -ForegroundColor Red
        exit 1
    }
    if ($geom -notmatch "MAX_MB=(\d+)\s+P30_END=(\d+)") {
        throw "Неожиданная геометрия разделов sda: $geom"
    }
    $MaxMb = [int64]$Matches[1]
    $P30End = [int64]$Matches[2]
    if ($P30End -lt 9500 -or $P30End -gt 13000) {
        throw "Небезопасная граница sda30 ($P30End MB). Разметка отменена."
    }

    $EspStart = $P30End
    $EspSizeMb = 512
    $EspEnd = $EspStart + $EspSizeMb
    $TotalFreeMb = $MaxMb - $EspEnd
    $AndroidMinMb = 10000
    $MaxDualGb = [int][math]::Floor(($TotalFreeMb - $AndroidMinMb) / 1000)
    $SingleGb = [int][math]::Floor($TotalFreeMb / 1000)

    Write-Host ""
    Write-Host "==============================================================" -ForegroundColor Cyan
    Write-Host "  Разметка накопителя Xiaomi Pad 5 (общий объём: $([int]($MaxMb / 1000)) ГБ)" -ForegroundColor Cyan
    Write-Host "  Системные разделы Android (sda1..sda30 до $P30End МБ) НЕ затрагиваются."
    Write-Host "==============================================================" -ForegroundColor Cyan
    Write-Host "  [1] Dual-Boot   : Android + Armada OS  (выбор размера Armada: 25..$MaxDualGb ГБ)"
    Write-Host "  [2] Triple-Boot : Android + Windows + Armada OS (выбор размера для обеих ОС)"
    Write-Host "  [3] Single-Boot : Только Armada OS на весь диск (~$SingleGb ГБ, без Android)"
    Write-Host ""
    $choice = Read-Host "Выберите схему разметки [1-3]"

    $WinMb = 0; $LinuxMb = 0; $KeepAndroid = 1
    switch ($choice) {
        "1" {
            $rec = [int]($MaxDualGb / 2)
            $lgb = [int](Read-Host "Сколько ГБ выделить под Armada OS (min 25, max $MaxDualGb, реком. $rec)")
            if ($lgb -lt 25 -or $lgb -gt $MaxDualGb) { throw "Размер Armada OS должен быть от 25 до $MaxDualGb ГБ." }
            $LinuxMb = $lgb * 1000
        }
        "2" {
            $maxWin = $MaxDualGb - 25
            $wgb = [int](Read-Host "Сколько ГБ выделить под Windows (min 30, max $maxWin)")
            $maxLin = [int][math]::Floor(($TotalFreeMb - $AndroidMinMb - $wgb * 1000) / 1000)
            if ($wgb -lt 30 -or $maxLin -lt 25) { throw "Недостаточно места (Windows >= 30 ГБ, Armada >= 25 ГБ, Android >= 10 ГБ)." }
            $lgb = [int](Read-Host "Сколько ГБ выделить под Armada OS (min 25, max $maxLin)")
            if ($lgb -lt 25 -or $lgb -gt $maxLin) { throw "Размер Armada OS должен быть от 25 до $maxLin ГБ." }
            $WinMb = $wgb * 1000
            $LinuxMb = $lgb * 1000
        }
        "3" {
            $KeepAndroid = 0
            $LinuxMb = $TotalFreeMb
        }
        default { Write-Host "Отменено."; exit 0 }
    }

    $WinEnd = $EspEnd + $WinMb
    $LinuxEnd = $WinEnd + $LinuxMb
    $AndroidGb = [int][math]::Floor(($MaxMb - $LinuxEnd) / 1000)

    Write-Host ""
    Write-Host "=== Итоговая таблица разделов ===" -ForegroundColor Yellow
    Write-Host "  ESP (sda31)       : $EspSizeMb МБ (FAT32, ESPNABU)"
    if ($WinMb -gt 0) { Write-Host "  Windows (win)     : $([int]($WinMb / 1000)) ГБ (NTFS, WINNABU)" }
    Write-Host "  Armada OS (linux) : $([int]($LinuxMb / 1000)) ГБ (ext4)"
    if ($KeepAndroid -eq 1) {
        Write-Host "  Android (userdata): $AndroidGb ГБ (f2fs/ext4)"
    } else {
        Write-Host "  Android (userdata): НЕТ (Single-Boot: 100% диска отдано Armada OS)"
    }
    Write-Host ""
    Write-Host "ВНИМАНИЕ: Пользовательские данные Android (userdata) будут ОТФОРМАТИРОВАНЫ!" -ForegroundColor Red
    $conf = Read-Host "Введите YES для подтверждения"
    if ($conf -cne "YES") { Write-Host "Отменено. Ничего не изменено."; exit 0 }

    New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
    Invoke-AdbRootScript "set -e`nsgdisk --backup=/tmp/sda_gpt_pre_partition.bak /dev/block/sda"
    Invoke-Adb @("pull", "/tmp/sda_gpt_pre_partition.bak", (Join-Path $BackupDir "sda_gpt_pre_partition.bak"))

    $partScript = @"
set -e
disk=/dev/block/sda
umount -lf /data /sdcard /cache /metadata /dev/block/by-name/userdata /dev/block/by-name/esp /dev/block/by-name/linux /dev/block/by-name/win 2>/dev/null || true
for p in 38 37 36 35 34 33 32 31; do parted -s "`$disk" rm "`$p" 2>/dev/null || true; done
sgdisk --resize-table 64 "`$disk"
parted -s "`$disk" mkpart esp fat32 ${EspStart}MB ${EspEnd}MB
parted -s "`$disk" set 31 esp on
next_p=32
if [ $WinMb -gt 0 ]; then
    parted -s "`$disk" mkpart win ntfs ${EspEnd}MB ${WinEnd}MB
    win_p=`$next_p; next_p=`$((next_p + 1))
fi
if [ $KeepAndroid -eq 1 ]; then
    parted -s "`$disk" mkpart linux ext4 ${WinEnd}MB ${LinuxEnd}MB
    linux_p=`$next_p; next_p=`$((next_p + 1))
    parted -s "`$disk" mkpart userdata ext4 ${LinuxEnd}MB 100%
    data_p=`$next_p
else
    parted -s "`$disk" mkpart linux ext4 ${WinEnd}MB 100%
    linux_p=`$next_p
fi
sync
partprobe "`$disk" 2>/dev/null || blockdev --rereadpt "`$disk" 2>/dev/null || true
sleep 2
if command -v mkfs.fat >/dev/null 2>&1; then mkfs.fat -F32 -s1 "`${disk}31" -n ESPNABU; elif command -v mkfs.vfat >/dev/null 2>&1; then mkfs.vfat -F 32 -n ESPNABU "`${disk}31"; fi
if [ $WinMb -gt 0 ] && command -v mkfs.ntfs >/dev/null 2>&1; then mkfs.ntfs -f "`${disk}`${win_p}" -L WINNABU; fi
mke2fs -t ext4 -F -L linux "`${disk}`${linux_p}"
if [ $KeepAndroid -eq 1 ]; then
    if command -v make_f2fs >/dev/null 2>&1; then make_f2fs -f -g android "`${disk}`${data_p}" || mke2fs -t ext4 -F "`${disk}`${data_p}"; else mke2fs -t ext4 -F "`${disk}`${data_p}"; fi
    [ -b /dev/block/by-name/metadata ] && mke2fs -t ext4 -F /dev/block/by-name/metadata >/dev/null 2>&1 || true
fi
command -v fixgpt >/dev/null 2>&1 && fixgpt || sgdisk -e "`$disk" 2>/dev/null || true
parted -s "`$disk" unit GB print | tail -n 10
"@
    Invoke-AdbRootScript $partScript
    Write-Host "==> Разметка завершена! Перезагрузите Recovery (Reboot -> Recovery) и запустите установку Armada OS." -ForegroundColor Green
    exit 0
}

# ==============================================================================
# MODE: -Restore
# ==============================================================================
if ($Restore) {
    Require-AdbFastboot
    $espBk = Join-Path $Restore "esp.img"
    if (-not (Test-Path $espBk)) { throw "Не найден файл: $espBk" }
    Resolve-FbSerial
    $restored = $false
    foreach ($slot in @("_a", "_b")) {
        $b = Join-Path $Restore "boot$slot.img"
        if (Test-Path $b) {
            Write-Host "==> Восстановление boot$slot из $b..." -ForegroundColor Cyan
            Invoke-Fastboot @("flash", "boot$slot", $b)
            $restored = $true
        }
    }
    if (-not $restored) { throw "В $Restore не найдено ни boot_a.img, ни boot_b.img" }
    Write-Host "==> Восстановление esp из $espBk..." -ForegroundColor Cyan
    Invoke-Fastboot @("flash", "esp", $espBk)
    Write-Host "==> Восстановлено! Перезагрузка в Android..." -ForegroundColor Green
    Invoke-Fastboot @("reboot")
    exit 0
}

# ==============================================================================
# MODE: -Check
# ==============================================================================
if ($Check) {
    Require-AdbFastboot
    Write-Host "adb      : $AdbBin"
    Write-Host "fastboot : $FbBin"
    Write-Host "zstd     : $(if ($ZstdBin) { $ZstdBin } else { 'НЕ НАЙДЕН' })"
    Resolve-AdbSerial
    Test-TabletPreflight -RequireParts $false
    exit 0
}

# ==============================================================================
# MODE: -UpdateKernel
# ==============================================================================
if ($UpdateKernel) {
    if (-not $EfiPath) { $EfiPath = Join-Path $ArtDir "armada-nabu.efi" }
    if (-not (Test-Path $EfiPath)) { throw "Не найден файл UKI: $EfiPath" }
    Require-AdbFastboot
    Resolve-AdbSerial
    Test-TabletPreflight -RequireParts $true
    Write-Host "==> Обновление /EFI/armada/armada-nabu.efi на ESP (игры и rootfs сохраняются)..." -ForegroundColor Cyan
    $remoteEfi = if ($script:DirectRoot) { "/tmp/armada-nabu.efi" } else { "/data/local/tmp/armada-nabu.efi" }
    Invoke-Adb @("push", $EfiPath, $remoteEfi)
    Invoke-AdbRootScript @"
set -e
mkdir -p /tmp/esp_upd
umount -lf /dev/block/by-name/esp 2>/dev/null || true
mount /dev/block/by-name/esp /tmp/esp_upd
mkdir -p /tmp/esp_upd/EFI/armada
cp -f $remoteEfi /tmp/esp_upd/EFI/armada/armada-nabu.efi
sync
ls -lh /tmp/esp_upd/EFI/armada/armada-nabu.efi
umount /tmp/esp_upd
rm -rf /tmp/esp_upd $remoteEfi
"@
    Write-Host "==> Ядро UKI успешно обновлено!" -ForegroundColor Green
    exit 0
}

# ==============================================================================
# MODE: -SingleBoot
# ==============================================================================
if ($SingleBoot) {
    Require-AdbFastboot
    $EfiTarPath = Join-Path $ArtDir "armada-nabu-dualboot-efi.tar.gz"
    Verify-Checksums -Dir $ArtDir
    $RootfsPath = Expand-RootfsIfNeeded -Dir $ArtDir
    if (-not (Test-Path $EfiTarPath)) { throw "Не найден $EfiTarPath" }
    Resolve-AdbSerial
    Test-TabletPreflight -RequireParts $true
    Write-Host "ВНИМАНИЕ: Single-Boot перезапишет boot_a и boot_b чистым UEFI (без Android)!" -ForegroundColor Red
    if ((Read-Host "Введите YES для подтверждения") -cne "YES") { exit 0 }

    New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
    $slot = $script:ActiveSlot
    $stage = if ($script:DirectRoot) { "/tmp/armada_inst" } else { "/data/local/tmp/armada_inst" }
    Invoke-AdbRootScript "set -e`nmkdir -p $stage`ndd if=/dev/block/by-name/boot$slot of=$stage/boot$slot.orig.img bs=4M 2>/dev/null`ndd if=/dev/block/by-name/esp of=$stage/esp.orig.img bs=4M 2>/dev/null`nchmod 644 $stage/*"
    if (-not (Test-Path (Join-Path $BackupDir "boot$slot.img"))) { Invoke-Adb @("pull", "$stage/boot$slot.orig.img", (Join-Path $BackupDir "boot$slot.img")) }
    if (-not (Test-Path (Join-Path $BackupDir "esp.img"))) { Invoke-Adb @("pull", "$stage/esp.orig.img", (Join-Path $BackupDir "esp.img")) }
    Invoke-Adb @("push", $EfiTarPath, "$stage/efi_dbkp.tar.gz")
    Invoke-AdbRootScript @"
set -e
cd $stage
rm -rf unpacked esp_mnt && mkdir -p unpacked esp_mnt
tar -xzf efi_dbkp.tar.gz -C unpacked
umount -lf /dev/block/by-name/esp 2>/dev/null || true
mount /dev/block/by-name/esp esp_mnt
rm -rf esp_mnt/EFI/BOOT esp_mnt/EFI/Boot esp_mnt/EFI/armada esp_mnt/EFI/android
mkdir -p esp_mnt/EFI && cp -rf unpacked/EFI/. esp_mnt/EFI/
sync && umount esp_mnt
cp -f unpacked/DBKP/uefi.img $stage/uefi.img && chmod 644 $stage/uefi.img
"@
    $uefiLocal = Join-Path $BackupDir "uefi.img"
    Invoke-Adb @("pull", "$stage/uefi.img", $uefiLocal)
    Invoke-AdbRootScript "rm -rf $stage"
    Invoke-Adb @("reboot", "bootloader")
    Wait-FastbootDevice
    Test-FastbootPartFits -Part "linux"
    Invoke-Fastboot @("flash", "linux", $RootfsPath)
    Invoke-Fastboot @("flash", "boot_a", $uefiLocal)
    Invoke-Fastboot @("flash", "boot_b", $uefiLocal)
    Invoke-Fastboot @("reboot")
    exit 0
}

# ==============================================================================
# MODE: Universal Dual-Boot / Triple-Boot Install (ANY Android ROM, slot _a/_b)
# ==============================================================================
Require-AdbFastboot
$EfiTarPath = Join-Path $ArtDir "armada-nabu-dualboot-efi.tar.gz"
Verify-Checksums -Dir $ArtDir
$RootfsPath = Expand-RootfsIfNeeded -Dir $ArtDir
if (-not (Test-Path $EfiTarPath)) { throw "Не найден $EfiTarPath" }

Resolve-AdbSerial
Test-TabletPreflight -RequireParts $true

$slot = $script:ActiveSlot
$stage = if ($script:DirectRoot) { "/tmp/armada_inst" } else { "/data/local/tmp/armada_inst" }

Write-Host "==> [1/5] Резервное копирование boot$slot, vendor_boot$slot, esp и GPT в $BackupDir" -ForegroundColor Cyan
New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
Invoke-AdbRootScript @"
set -e
mkdir -p $stage && chmod 777 $stage
[ -f $stage/boot$slot.orig.img ] || dd if=/dev/block/by-name/boot$slot of=$stage/boot$slot.orig.img bs=4M 2>/dev/null
if [ -b /dev/block/by-name/vendor_boot$slot ] && [ ! -f $stage/vendor_boot$slot.orig.img ]; then
  dd if=/dev/block/by-name/vendor_boot$slot of=$stage/vendor_boot$slot.orig.img bs=4M 2>/dev/null || true
fi
dd if=/dev/block/by-name/esp of=$stage/esp.orig.img bs=4M 2>/dev/null
sgdisk --backup=$stage/sda_gpt.bak /dev/block/sda 2>/dev/null || true
chmod 644 $stage/*
"@

$bkBoot = Join-Path $BackupDir "boot$slot.img"
$bkVb   = Join-Path $BackupDir "vendor_boot$slot.img"
$bkEsp  = Join-Path $BackupDir "esp.img"
$bkGpt  = Join-Path $BackupDir "sda_gpt.bak"
if (-not (Test-Path $bkBoot)) { Invoke-Adb @("pull", "$stage/boot$slot.orig.img", $bkBoot) }
if (-not (Test-Path $bkVb))   { & $AdbBin -s $script:Serial pull "$stage/vendor_boot$slot.orig.img" $bkVb 2>$null | Out-Null }
if (-not (Test-Path $bkEsp))  { Invoke-Adb @("pull", "$stage/esp.orig.img", $bkEsp) }
& $AdbBin -s $script:Serial pull "$stage/sda_gpt.bak" $bkGpt 2>$null | Out-Null

Write-Host "==> [2/5] Отправка пакета rEFInd + UKI + DBKP на планшет" -ForegroundColor Cyan
Invoke-Adb @("push", $EfiTarPath, "$stage/efi_dbkp.tar.gz")

Write-Host "==> [3/5] Установка rEFInd на ESP (с сохранением Windows при наличии) и патч boot$slot через DBKP" -ForegroundColor Cyan
Invoke-AdbRootScript @"
set -e
cd $stage
rm -rf unpacked esp_mnt && mkdir -p unpacked esp_mnt
tar -xzf efi_dbkp.tar.gz -C unpacked

umount -lf /dev/block/by-name/esp 2>/dev/null || true
mount /dev/block/by-name/esp esp_mnt
HAS_WIN_EFI=0
[ -f esp_mnt/EFI/Microsoft/Boot/bootmgfw.efi ] && HAS_WIN_EFI=1
rm -rf esp_mnt/EFI/BOOT esp_mnt/EFI/Boot esp_mnt/EFI/armada esp_mnt/EFI/android
mkdir -p esp_mnt/EFI
cp -rf unpacked/EFI/. esp_mnt/EFI/
if [ "`$HAS_WIN_EFI" -eq 1 ]; then
  cat >> esp_mnt/EFI/BOOT/refind.conf <<'WIN_ENTRY'

menuentry "Windows" {
    icon /EFI/BOOT/themes/refind-theme-regular/icons/512-192/os_win8.png
    loader /EFI/Microsoft/Boot/bootmgfw.efi
}
WIN_ENTRY
fi
sync
umount esp_mnt

if [ -b /dev/block/by-name/win ] && [ ! -b /dev/block/by-name/linux ]; then
  WIN_DEV="`$(readlink -f /dev/block/by-name/win)"
  WIN_PART="`${WIN_DEV#/dev/block/sda}"
  if [ -n "`$WIN_PART" ]; then
    sgdisk --change-name="`${WIN_PART}:linux" --typecode="`${WIN_PART}:8300" /dev/block/sda
    partprobe /dev/block/sda 2>/dev/null || blockdev --rereadpt /dev/block/sda 2>/dev/null || true
  fi
fi

cd unpacked/DBKP
chmod 755 magiskboot DualBootKernelPatcher
cp $stage/boot$slot.orig.img boot.img
KSZ="`$(./magiskboot verify boot.img 2>&1 | grep KERNEL_SZ | awk -F'[][]' '{print `$2}' || true)"
if [ -n "`$KSZ" ] && [ "`$KSZ" -lt 5000000 ]; then
  echo "ERROR: boot$slot contains raw UEFI (KERNEL_SZ=`$KSZ), not an Android kernel!" >&2
  exit 1
fi
./magiskboot unpack -h boot.img
./DualBootKernelPatcher kernel SM8150_EFI.fd patchedKernel DualBoot.Sm8150.cfg ShellCode.NabuPStore.bin
FD_SIZE=`$(stat -c %s SM8150_EFI.fd)
if ! tail -c "`$FD_SIZE" patchedKernel | cmp -s - SM8150_EFI.fd; then
  set -- `$(od -An -tu4 -j32 -N24 kernel)
  if [ "`$#" -eq 6 ] && [ "`$1:`$2:`$3:`$4:`$6" = "2680160256:0:`$FD_SIZE:0:0" ] && [ "`$5" -gt 0 ]; then
    head -c "`$5" patchedKernel > kernel.new
    cat SM8150_EFI.fd >> kernel.new
    mv -f kernel.new patchedKernel
  fi
fi
mv -f patchedKernel kernel
./magiskboot repack boot.img
test -s new-boot.img
cp -f new-boot.img $stage/boot${slot}_dbkp.img
chmod 644 $stage/boot${slot}_dbkp.img
"@

$bkDbkp = Join-Path $BackupDir "boot${slot}_dbkp.img"
Invoke-Adb @("pull", "$stage/boot${slot}_dbkp.img", $bkDbkp)
Invoke-AdbRootScript "rm -rf $stage"

Write-Host "==> [4/5] Перезагрузка в fastboot и прошивка Armada OS (linux) + DBKP (boot$slot)" -ForegroundColor Cyan
Invoke-Adb @("reboot", "bootloader")
Wait-FastbootDevice
Test-FastbootPartFits -Part "linux"

Invoke-Fastboot @("flash", "linux", $RootfsPath)
Invoke-Fastboot @("flash", "boot$slot", $bkDbkp)

Write-Host "==> [5/5] Готово! Перезагружаем планшет в меню rEFInd (Armada OS / Android)!" -ForegroundColor Green
Invoke-Fastboot @("reboot")
