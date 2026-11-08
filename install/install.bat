@echo off
rem install.bat - copy the driver files into place from the share or transfer disk.
rem Run from the directory holding the files; reboot afterwards. First-time
rem installation goes through Device Manager "Update Driver" with nv50.inf,
rem which puts all four files into SYSTEM and registers the driver tab
rem (nv50cpl.dll; without the INF: regedit /s nv50cpl.reg once).
set WD=%WINDIR%
copy /y nv50.drv      %WD%\SYSTEM\
copy /y nv50hal.dll   %WD%\SYSTEM\
copy /y nv50core.vxd  %WD%\SYSTEM\
copy /y nv50cpl.dll   %WD%\SYSTEM\
echo files copied; reboot to load the new driver.
