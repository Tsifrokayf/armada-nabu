@echo off
chcp 65001 >nul
setlocal
title Armada OS Installer - Xiaomi Pad 5 (nabu)

echo ==============================================================
echo   Armada OS Dual-Boot Installer for Xiaomi Pad 5 (nabu)
echo ==============================================================
echo.
echo   [1] Установить Armada OS (Dual-Boot рядом с Android/HyperOS)
echo   [2] Обновить только ядро UKI (armada-nabu.efi, игры сохранятся)
echo   [3] Проверить подключение, root и разделы планшета
echo   [4] Откат на чистый Android/HyperOS (из резервной копии)
echo   [0] Выход
echo.
set /p CHOICE="Выберите действие [1-4]: "

if "%CHOICE%"=="1" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-dualboot.ps1" -ArtDir "%~dp0"
    goto :done
)
if "%CHOICE%"=="2" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-dualboot.ps1" -UpdateKernel -ArtDir "%~dp0"
    goto :done
)
if "%CHOICE%"=="3" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-dualboot.ps1" -Check
    goto :done
)
if "%CHOICE%"=="4" (
    set /p BKDIR="Путь к папке бэкапа [Enter = %USERPROFILE%\Downloads\nabu_armada_backup]: "
    if "%BKDIR%"=="" set "BKDIR=%USERPROFILE%\Downloads\nabu_armada_backup"
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flash-dualboot.ps1" -Restore "%BKDIR%"
    goto :done
)
exit /b 0

:done
echo.
pause
