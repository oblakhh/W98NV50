# tools/vm: the host side of the card and the VM

Here you find the shell and Python scripts that run on the Linux host:
they set the host up, move the card between nouveau and vfio-pci, start
and drive the Windows 98 VM, deploy builds into it, run its tests and
read its screen. Every script sources `vm.conf` for paths, addresses and
devices, so edit that file for your machine. How a session goes is in
[docs/tools.md](../../docs/tools.md), and the setup they assume in
[docs/environment.md](../../docs/environment.md).

"Needs" says what a script needs beyond the host and the card: the VM
(a running guest), the agent (rcagent in the guest), a capture device,
root (through the sudoers rules of `host-setup.sh`).

## Setup and the card

| Script | What | Needs |
| --- | --- | --- |
| `vm.conf` | paths, devices and defaults every script here sources (docs/environment.md 5.1) | |
| `host-setup.sh` | root-side setup, idempotent: nouveau blacklisted and out of the initramfs, driverctl's hook copied to `/etc`, `/dev/vfio` group, sudoers, the bind and iGPU helpers, the udev rule of the external USB keyboard and mouse, mutter's ignore rule. It refuses without `SUDO_USER` | `sudo` once |
| `w98nv50-gpu-bind` | root-owned helper: `driver_override`, unbind, `drivers_probe` for the card's address fixed in the file. It refuses while QEMU runs (`driverctl unset-override` does nothing on kernel 7.0) | root (sudoers) |
| `w98nv50-igpu-vgamem` | root-owned helper: the iGPU's VGA memory decode (Miscellaneous Output bit 1) `off`/`on`/`status` for the address fixed in the file, through `/dev/port`, and only that bit changes | root (sudoers) |
| `switch-gpu.sh nouveau\|vfio` | moves the card between nouveau and vfio-pci through the bind helper | root (sudoers) |
| `igpu-vga.sh off\|on\|status\|vgamem-off\|vgamem-on` | the iGPU's PCI I/O decode around VM runs (without `off` the card's option ROM does not finish), and its VGA memory decode (without `vgamem-off` and the iGPU first, the guest's 0xA0000 accesses end in the iGPU: text modes are dots), written by `w98nv50-igpu-vgamem` when installed, else through the stopped VM's monitor | root (sudoers) |
| `vbe-modes.sh`, `vbe-iso/boot/grub/grub.cfg` | the card's VBE mode list through GRUB's `videoinfo` in a throwaway passthrough VM. `VBE_STD=1` is a self-test on QEMU's VGA, and `VBE_ROMFILE=none` lets QEMU read the ROM BAR | |
| `make-transfer.sh` | creates `$DISK` (8 GB qcow2) and `$TRANSFER` (2 GiB, MBR + FAT32 at 1 MiB), once per setup | |
| `make-games.sh [src]` | builds the games disk (E:) from `$GAMES_SRC`, CD images left out. It refuses while a VM has it | VM off |

## The VM

| Script | What | Needs |
| --- | --- | --- |
| `run-win98.sh [std\|install ISO [KERNEL]]` | starts the VM: the card passed through, QEMU's standard VGA, or an installer (QuickInstall's `-kernel` path included), with the `VM_*` variables of docs/environment.md 5.6. It switches the iGPU's decode off and back and starts `romguard.py` | |
| `romguard.py` | keeps the guest's video ROM shadow (0xC0000-0xCFFFF) as the POST left it: polls it through the monitor, writes it back through the gdb stub after the VDD's blank fill, its log times in ms. `run-win98.sh` starts it. It is needed as long as QEMU does not honour the read-only PAM range under KVM | VM |
| `vmctl.py` | the VM's HMP monitor: `shot`, `keys`, `type`, `hmp`, `wait-quit`, `click` | VM |
| `vgatext.py [--wait TEXT [--keys K,K] \| --prompt]` | the VGA text screen at 0xB8000 through the monitor, the card's own with it passed through: prints it, or waits for a text (the startup menu, then its keys) or for a DOS prompt. The way into "Command prompt only" (docs/testing.md 3.2.18) | VM |
| `vm-input.sh attach\|detach` | attaches or detaches the host's keyboard and mouse to a running VM (evdev) and sets `mouse_set 2` | VM, `setfacl` once per boot |
| `vmget.sh FILE...` | copies files off C: from a raw copy of the qcow2 (stale for files written in the current boot) | |
| `w9xreg.py FILE SUBSTRING`, `w9xreg.py --diff OLD NEW [SUBSTRING]` | prints keys of a Windows 9x registry file (CREG), and with `--diff` what changed between two, key by key | |
| `regsnap.sh take DIR`, `regsnap.sh diff A B` | the guest's SYSTEM.DAT, USER.DAT, SYSTEM.INI, WIN.INI and boot logs off C: (the VM off), and what changed between two such takes: the registry through `w9xreg.py --diff`, the INI files through `diff` (what Windows writes at a failed display start, docs/ddi/runtime.md 12) | VM off |
| `install-display.sh 'd:\nv50'` | installs a display driver from an INF by driving Display Properties blind (Have Disk, restart). Its key sequence was proven on the VBEMP snapshot `p2-base` before the driver tab existed, so recheck it before use | VM |
| `poststate.py OUTDIR [--stay] [--wait S]` | what of the card's state survives a VM start, and whether Windows boots from it: starts the VM held before its first instruction (`VM_HOLD`), dumps PMC, PBUS, PFIFO, PFB's fault registers and PDISPLAY through the monitor there (BAR0 assigned for the moment through the guest's configuration ports), again when SeaBIOS has locked the ROM shadow and on the desktop, samples the card's line of `/proc/interrupts` every second, waits for the driver and the agent, prints the VxD's error, storm-guard and attempt lines, shuts Windows down. The dumps are in `nv50tool dump`'s format | agent |
| `eipsample.py [--seconds S] [--hz N] [--module NAME=BASE[:SIZE][,NMFILE]]... [--out FILE]` | a sampling profile of the guest through the monitor: EIP and CS from `info registers` 25 to 40 times a second (each sample a short connection, so `romguard.py` keeps polling), the shares by ring, by module and, with an `nm -n` listing of the module's unstripped image, by function (for nv50gl.dll an unstripped copy linked with the Makefile's recipe without `-s` has the same addresses). The host's `perf` may not sample the guest (`kernel.perf_event_paranoid` 4) | VM |
| `vbetrace.py on\|off`, `vbetrace.py marks TRACE`, `vbetrace.py cut TRACE FROM TO [--all]` | QEMU's trace of the card's trapped accesses (BAR5's I/O window, the VGA ports and memory) with the guest's log lines in the same file: `on`/`off` switch the events through the monitor in a VM started with `VM_TRACE`, `cut` decodes what lies between two log lines (BAR5 as register reads and writes, CRxx/SRxx/GRxx, the I2C ports' transactions) (docs/environment.md 5.22) | VM |
| `fbdump.py ADDR W H PITCH BPP out.png` | reads a surface out of the guest's memory through QEMU's `memsave`, exactly, as PNG. `--phys` reads guest physical memory (`pmemsave`), e.g. a VBE desktop in the card's BAR1 before rcagent runs, and `--sock` takes another VM's monitor | VM |

## Builds into the guest, and the test loop

| Script | What | Needs |
| --- | --- | --- |
| `package.sh` | gathers the driver and the guest tools into `install/out/` (and rcagent's build from `$RCAGENT_DIR`, default `../rcagent`, into `out/bench`: `RCAGENT.EXE`, its `.reg` files, `RCINPUT.VXD`). It is the last step of `make win98` | |
| `deploy.sh` | copies `install/out/` (or `DEPLOY_OUT`, e.g. another worktree's build for an A/B) to the share directory and, with the VM off, onto the transfer disk (`D:\NV50`, `D:\BENCH`, `D:\DEVCOPY.BAT`). It refuses `install/*.bat` without CRLF. `make deploy` runs it | |
| `cycle.sh` | restarts the VM with the current build: graceful shutdown, `deploy.sh`, boot with the rcagent port forwarded, steers the startup menu, waits for the display driver | agent |
| `runtest.sh NAME ARGS` | runs `D:\BENCH\NAME.EXE ARGS` through Start > Run, waits for its `NAME: done` line, saves its log to `$OUT`, prints lines, failures and HAL FAULT lines, and gives an exit code for scripts | VM |
| `gates.sh [--hal]` | the six VM gates through `runtest.sh` (ddtest, d3dtest, d3dtest legacy, d3d8test, d3d8test fsaa, gammatest, and with `--hal` haltest too), summary in `$OUT/gates.txt` | VM |
| `run3dm.sh NAME` | 3DMark2001 SE's default benchmark from the desktop shortcut, score and details captured to `$OUT` | VM, a quiet host |
| `dosbox-rt.sh N` | opens an MS-DOS Prompt, N Alt+Enter round trips, `exit`. It checks a picture after every switch (`DOSBOX_PICTURE=0`: not, for a card without a screen), every mode set's result, `[E]` lines and the mini-VDD's release | VM, agent, capture device for the picture check |
| `gl-dosbox.sh N` | `gldemo always` in a window, an MS-DOS Prompt switched N times between full screen and window. It checks nv50gl.dll's log (the display seen going each time, frames dropped, the copies back, gldemo's picture right at the end, no failed mode set, no FAULT or `[E]` line). The summary is `$OUT/gl-dosbox.txt`. It needs `romguard.py` running. `GLDOSBOX_PICTURE=1` keeps a capture of each step (`$OUT/gl-dosbox-LABEL.png`) | VM, agent (capture device for the pictures) |
| `glrun.sh NAME ARGS` | waits up to 90 s for rcagent (it answers a little after the display driver is up), copies the built nv50gl.dll into the guest's SYSTEM directory and `NAME.exe` to `C:\GLT` through rcagent, runs it and prints runtest.sh's line. No restart is needed (the DLL can be replaced while no process has it loaded). `GLRUN_NOWAIT=1` starts it and returns | agent |
| `nvreg.sh NAME VALUE\|del ...` | sets or deletes DWORDs under the guest's `HKLM\Software\W98NV50\nv50` through rcagent (a .reg file merged by `regedit /s`): the switches that are not settings (docs/testing.md 2.3) | agent |

Logs and captures of these scripts go to `$OUT` (`tmp/vm` in the
repository, gitignored).

## The screen

| Script | What | Needs |
| --- | --- | --- |
| `capd.py`, `capd-install.sh` | the one reader of the capture device, a systemd user service from login (`w98nv50-capd`): keeps the stream open all the time (the card's machine sees the device's EDID only then), writes `latest.jpg`, fans the frames out to any number of clients on `stream.sock`, reads again after a re-plug, restarts a reader whose frames come at the wrong size | capture device |
| `capview.sh [--no-window] [--swap]` | a live window on the capture device: a client of capd (open and close it at will). Without capd it reads the device itself | capture device |
| `capshot.py out.png [--skip N] [--frame auto\|ycbcr\|gbr] [--raw]` | one frame (capd's `latest.jpg` when fresh, else the device), colour planes put back where the frame needs it (`--frame` says so instead of the guess), no-signal frames skipped (exit 3) | capture device |
| `camshot.sh OUT.jpg [skip]` | one frame from a webcam aimed at a monitor (`CAM=/dev/videoN`): fixed exposure, continuous autofocus, 60 frames skipped | webcam |

Leave the capture device to capd while it runs: the device takes one
reader at a time (docs/environment.md 5.14).

## Not here

The deploy share's directory `deploy/` (gitignored contents). The Linux
card tools are in `tools/linux/`, the guest programs in `tools/win98/`,
the remote-control shim in `tools/remote/`.
