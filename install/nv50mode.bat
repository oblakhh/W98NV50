@echo off
rem nv50mode.bat - for the DOS prompt (F8 at boot, "Command prompt only"): imports
rem nv50mode.reg with the real-mode REGEDIT, so that Windows starts on the nvlegacy driver (640x480, True Color)
rem (install\BAREMETAL.md). Run it from the folder it is in; vgamode.bat goes
rem the other way.
if "%windir%"=="" set windir=C:\WINDOWS
if not exist nv50mode.reg goto nofile
%windir%\regedit.exe /L:%windir%\system.dat /R:%windir%\user.dat nv50mode.reg
echo Done. Windows starts on the nvlegacy driver (640x480, True Color) from the next start on.
goto end
:nofile
echo Run nv50mode.bat from the folder that holds nv50mode.reg.
:end
