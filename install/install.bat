@echo off
rem install.bat - copies the driver's files over an installed driver, from the kit's
rem folder (INSTALL.md section 7), the share or the transfer disk. Run it in the folder
rem that holds the files, best from the DOS prompt (F8 at boot, "Command prompt only"):
rem under Windows the running driver holds its files. Restart afterwards. The first
rem installation goes through nv50.inf (INSTALL.md section 4), which also registers the
rem driver's tabs (without the INF: regedit /s nv50cpl.reg once) and the OpenGL driver
rem (regedit /s nv50gl.reg once). In plain DOS, COPY takes no folder that ends with a
rem backslash, and a "greater than" sign in a REM line makes a file.
set WD=%WINDIR%
if "%WD%"=="" set WD=C:\WINDOWS
copy /y nv50.drv      %WD%\SYSTEM
copy /y nv50hal.dll   %WD%\SYSTEM
copy /y nv50core.vxd  %WD%\SYSTEM
copy /y nv50cpl.dll   %WD%\SYSTEM
copy /y nv50gl.dll    %WD%\SYSTEM
echo files copied; reboot to load the new driver.
