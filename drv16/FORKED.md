# Files forked from vmdisp9x

docs/architecture.md section 4.1: nv50.drv is forked from vmdisp9x's display
driver (JHRobotics/vmdisp9x @ 767761d, which builds on Michal Necasek's
boxv9x). These files started as copies of the upstream files and are
modified for W98NV50; the upstream copyright notices stay in them, and
`LICENSE.vmdisp9x` is the repository license that covers the files
without their own notice. `LICENSE.boxv9x` holds boxv9x's notice as
the forked files carry it (Michal Necasek, Philip Kelley). The kit ships
the two as `VMDISP9X.TXT` and `BOXV9X.TXT` (`install/baremetal.sh`). Everything else in drv16/ (vbe.c, the
nv50core.vxd glue, `ddi16/`) is ours.

| Here | Upstream | Changes |
| --- | --- | --- |
| init.c | init.c | VxD connect replaced by nv50core.vxd's PM API (api.h); no FBHDA |
| enable.c | enable.c | framebuffer from VBE + GET_INFO bar1_lin instead of FBHDA |
| modes.c | modes.c | VBE through drv16/vbe.c and the native path (MODE_LIST/MODE_SET); every mode set and Disable report the screen (SCREEN_SET); no FBHDA, no SVGA/QEMU paths |
| palette.c | palette.c | VGA DAC ports (no FBHDA) through PALETTE_SET; DDIGammaRamp (from dibcall.c) through GAMMA_SET/GET |
| control.c | control.c | escapes: DCICOMMAND to our DirectDraw hand-off (dd.c), the private NV50_ESC_* escapes, OPENGL_GETINFO answers our ICD's name (NV50GL) instead of vmdisp9x's Mesa and wrapper names; the FBHDA and TV-out escapes removed |
| dibcall.c | dibcall.c | the display engine's hardware cursor on the native path (hwcur.c), the DIB engine's software cursor otherwise; DDIGammaRamp moved to palette.c; BitBlt is ours (accel.c), replacing the HWBLT stub |
| dibthunk.asm | dibthunk.asm | no forwarder for BitBlt |
| scrsw.c, sswhook.asm | scrsw.c, sswhook.asm | includes; SwitchToBgnd reports the screen not Windows' (SCREEN_SET), waits for the GPU and parks the native display |
| dbgprint.c | dbgprint.c | port 0xE9 only, no UART code; on a PC the lines go to nv50core.vxd's log ring (LOG_WRITE, api.h "log") |
| res/config.c, colortab.c, fonts.c, fonts120.c, fonttmpl.c | res/ | includes only |
| res/display.rcv | res/display.rcv | our names in the version block (credits kept); drv16/version.h is ours |
| res/nv50.rc | res/vesamini.rc | names |
| nv50.def | — | written fresh: the export ordinals of vesamini's link (ValidateMode.700 and DDIGammaRamp.32 included) |

Not forked: vmdisp9x's `ddk/*.h`, `minidrv.h` and `vmm.h` (headers are
written fresh, docs/history.md#2026-11-01-headers-written-fresh; `ddi16/`), its VxDs, `pm16_calls*.c`
(FBHDA protocol) and `dddrv.c` (its DirectDraw; ours is `dd.c` with nv50hal.dll).
