@echo off
chcp 65001 >nul
setlocal
title Armada OS Multi-Boot Installer - Xiaomi Pad 5 (nabu)

echo ========================================================================
echo   Armada OS Multi-Boot Installer for Xiaomi Pad 5 (nabu)
echo   Совместим с ЛЮБОЙ Android-прошивкой: MIUI, HyperOS 1-3, LineageOS,
echo   crDroid, PixelOS, AOSP (слоты _a/_b, Dual-Boot / Triple-Boot / Single)
echo ========================================================================
echo.
echo   [1] Установить Armada OS (Dual-Boot / Triple-Boot рядом с Android)
echo   [2] Разметить память с выбором объёма в ГБ (в TWRP / OrangeFox)
echo   [3] Установить Single-Boot (ТОЛЬКО Armada OS на весь диск, без Android)
echo   [4] Обновить только ядро UKI (armada-nabu.efi, игры сохранятся)
echo   [5] Проверить подключение, активный слот (_a/_b), root и разделы
echo   [6] Откат на чистый Android (из резервной копии)
echo   [0] Выход
echo.
set /p CHOICE="Выберите действие [1-6]: "

if "%CHOICE%"=="1" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-dualboot.ps1" -ArtDir "%~dp0"
    goto :done
)
if "%CHOICE%"=="2" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-dualboot.ps1" -Partition
    goto :done
)
if "%CHOICE%"=="3" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-dualboot.ps1" -SingleBoot -ArtDir "%~dp0"
    goto :done
)
if "%CHOICE%"=="4" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-dualboot.ps1" -UpdateKernel -ArtDir "%~dp0"
    goto :done
)
if "%CHOICE%"=="5" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-dualboot.ps1" -Check
    goto :done
)
if "%CHOICE%"=="6" (
    set /p BKDIR="Путь к папке бэкапа [Enter = %USERPROFILE%\Downloads\nabu_armada_backup]: "
    if "%BKDIR%"=="" set "BKDIR=%USERPROFILE%\Downloads\nabu_armada_backup"
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-dualboot.ps1" -Restore "%BKDIR%"
    goto :done
)
exit /b 0

:done
echo.
pause
