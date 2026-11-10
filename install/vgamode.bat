@echo off
rem vgamode.bat - for the DOS prompt (F8 at boot, "Command prompt only"): imports
rem vgamode.reg with the real-mode REGEDIT, so that Windows starts on its 16-colour VGA driver (vga.drv)
rem (install\BAREMETAL.md). Run it from the folder it is in; nv50mode.bat goes
rem the other way.
if "%windir%"=="" set windir=C:\WINDOWS
if not exist vgamode.reg goto nofile
%windir%\regedit.exe /L:%windir%\system.dat /R:%windir%\user.dat vgamode.reg
echo Done. Windows starts on its 16-colour VGA driver (vga.drv) from the next start on.
goto end
:nofile
echo Run vgamode.bat from the folder that holds vgamode.reg.
:end
