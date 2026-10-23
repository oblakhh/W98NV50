@echo off
rem install.bat - copy the driver files into place from the share or transfer disk.
rem Run from the directory holding the files; reboot afterwards. First-time
rem installation goes through Device Manager "Update Driver" with nv50.inf.
set WD=%WINDIR%
copy /y nv50.drv      %WD%\SYSTEM\
copy /y nv50hal.dll   %WD%\SYSTEM\
copy /y nv50core.vxd  %WD%\SYSTEM\VMM32\
echo files copied; reboot to load the new driver.
