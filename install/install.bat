@echo off
rem install.bat - copy the driver files into place from the share, the transfer disk
rem or the bare-metal kit (INSTALL.md). Run from the directory holding the files;
rem reboot afterwards. Best from the DOS prompt (F8 at boot, "Command prompt only",
rem or Shut Down > "Restart in MS-DOS mode"): under Windows the running driver
rem holds its files. First-time installation goes through Display Properties >
rem Settings > Advanced > Adapter > Change (or Device Manager "Update Driver") with
rem nv50.inf, which puts all five files into SYSTEM and registers the driver's tabs
rem (nv50cpl.dll; without the INF: regedit /s nv50cpl.reg once) and the OpenGL
rem driver (nv50gl.dll; without the INF: regedit /s nv50gl.reg once).
set WD=%WINDIR%
if "%WD%"=="" set WD=C:\WINDOWS
copy /y nv50.drv      %WD%\SYSTEM\
copy /y nv50hal.dll   %WD%\SYSTEM\
copy /y nv50core.vxd  %WD%\SYSTEM\
copy /y nv50cpl.dll   %WD%\SYSTEM\
copy /y nv50gl.dll    %WD%\SYSTEM\
echo files copied; reboot to load the new driver.
