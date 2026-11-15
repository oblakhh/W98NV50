@echo off
rem devcopy.bat - nvlegacy dev loop (docs/environment.md): lives at D:\DEVCOPY.BAT on the
rem transfer disk; C:\AUTOEXEC.BAT calls it, so the newest driver files are
rem in place before Windows loads them.
if exist D:\NV50\NV50.DRV copy D:\NV50\NV50.DRV C:\WINDOWS\SYSTEM\NV50.DRV > NUL
if exist D:\NV50\NV50CORE.VXD copy D:\NV50\NV50CORE.VXD C:\WINDOWS\SYSTEM\NV50CORE.VXD > NUL
if exist D:\NV50\NV50HAL.DLL copy D:\NV50\NV50HAL.DLL C:\WINDOWS\SYSTEM\NV50HAL.DLL > NUL
if exist D:\NV50\NV50CPL.DLL copy D:\NV50\NV50CPL.DLL C:\WINDOWS\SYSTEM\NV50CPL.DLL > NUL
if exist D:\NV50\NV50GL.DLL copy D:\NV50\NV50GL.DLL C:\WINDOWS\SYSTEM\NV50GL.DLL > NUL
