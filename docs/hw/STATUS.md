# Phase gate log

One entry per gate, newest first. A gate is passed only when the exit
criterion in DESIGN.md is met and the evidence is linked here.

| Date | Phase | Gate | Evidence | Passed by |
| --- | --- | --- | --- | --- |
| 2026-11-07 | 5 | The DX7 SDK Direct3D samples and 3DMark2000 run on the card | nv50hal.dll (DP2 DDI, fixed function through the shader compiler) with nv50.drv + nv50core.vxd on the GTS 250 in the Win98 SE VM: all 27 DX7.0a SDK Direct3D samples and the five tutorials run right, photographed (tests/sdk/README.md; BumpEarth's device rebuild and the Enumerate tutorial's T&L choice fail by the programs' own bugs, entries below); 3DMark2000 v1.1 default benchmark (1024x768x16, hardware T&L, triple buffering, 20 tests) completes, every scene photographed right, 4306 3DMarks, capped by the 60 Hz vertical blank (tests/games.md); d3dtest 0 failures, ddtest 0 failures. Since then (entries of 2026-11-04 to 11-06): the monks' vertex spikes in Adventure and a handle-table overflow during the benchmark were found and fixed, and the review fixes are in; rerun 2026-11-06 with all of them: 3DMark2000 completes at 4320 (fan control on), d3dtest 125 checks 0 failures (now every advertised Z/alpha function, blend factor, stencil op, DXT2/4, Z24X8), ddtest 0 failures at 1024x768x32 (H0/H1 fail on a 16-bit desktop, open), EnvCube right. MFCTex's preset effects not driven (tests/sdk/README.md). Sign-off run 2026-11-07: the owner watched a 3DMark2000 default benchmark on the analog monitor ("flawless") and played Unreal Tournament (Direct3D, with sound); Deus Ex hung loading a saved game (entry 2026-11-07, open) | the owner, 2026-11-07 |
| 2026-11-03 | 4 | All tests match the CPU interpreter (sm1 compiler, run on the GTS 250) | `make hw-test` (22 s, card on vfio-pci): `build/shader-gpu fixtures` 160 of 160 fixture programs match the interpreter bit for bit; `ff` 8110 checks, 0 failures (3394 vertex/pixel program runs, 1103 linked VP -> FP chains); `nv50` 3027 runs of test_nv50's direct-IR and random programs plus 24 linked vs_1_1 -> ps_1_4 draws at w = 1, 2, 0.5, 0 failures, also with the registers poisoned. Every difference from the interpreter is one the simulator reproduces in the card's mode (measured filter weights, MUL_ZERO_WINS). The simulator's assumptions measured (`assume`), hardware rules found and handled: texture results waited for only through the first register, write masks, filter weights, cube faces, coordinate wrap and NaN (entries below of 2026-11-03; shader/tests/gpu/README.md) | the owner |
| 2026-11-02 | 3 | SDK samples and a DirectDraw game run | nv50hal.dll with nv50.drv + nv50core.vxd (API 3) on the GTS 250 in the Win98 SE VM: the DX7.0a SDK DirectDraw samples DDEx1-DDEx5, Donuts, Stretch (plus Wormhole, FSWindow; DDOverlay reports no overlays) and Dink Smallwood 1.08 run right, photographed (tests/sdk/README.md, tests/games.md, entries below of 2026-11-02); `ddtest` 171 checks, 0 failures; flips paced by the display (59.8 a second by the host's clock). Owner tried the samples and the game himself. Open, outside the criterion: overlays not offered; the windowed DOS box issue from phase 2 | the owner |
| 2026-11-02 | 2 | Stable accelerated desktop, all modes | nv50.drv + nv50core.vxd on the GTS 250 in the Win98 SE VM: `gdibench matrix` 15 modes (640x480..1600x1200 at 8/16/32 bpp), 0 pixels different from the DIB engine; `gdibench soak 60` with the mouse moving, 2.9 million operations, 59 checks, 5 live mode switches, nothing on COM1; DOS box round trips, guest restarts, shutdown; owner tried it with his own keyboard and mouse (entries below, 2026-11-02). Open, outside the criterion: the windowed DOS box shows stale text after full screen (no mini-VDD functions yet); modes stop at 1600x1200 because the VBIOS lists nothing larger (native modesetting track) | the owner |
| 2026-11-01 | 1 | 2D blits on screen, 1 h stress clean. "On screen" decided by the owner 2026-11-01: blits verified pixel-exact by read-back count for phase 1; seeing them on the monitor is the first phase-2 milestone (HANDOVER.md §9.4) | `nv50tool fill-test`/`stress` read-back verification; 1 h `nv50tool stress 3600 3 1`, clean (`~/nvlegacy-traces/2026-11-01-stress-1h.log`, facts below) | the owner, on the rig |
| 2026-11-01 | 0 | VBE mode list and nouveau MMIO dumps in `ref/dumps/`; `nv50tool info` reads BOOT0 over VFIO | `ref/dumps/2026-11-01-vbe-modes.txt`; `ref/dumps/2026-11-01-after-modeset.txt`, `-after-3d.txt`; `nv50tool info` and the facts below | the owner, on the rig |

## Hardware facts established so far

Record here anything verified on the actual GTS 250, with the date and the
command or tool that produced it. Guesses go in `questions.md`, not here.

- 2026-11-01, `lspci -nnk -s 01:00`: PCI ID `10de:0615` rev a2, subsystem
  MSI `1462:1543`, at 0000:01:00.0 behind root port 00:01.0. No HDMI audio
  function. Host boot VGA is the iGPU (`boot_vga` 1 on 00:02.0, 0 on 01:00.0).
- 2026-11-01, `lspci -vv -s 01:00.0`: BAR0 16 MiB @ f6000000 (32-bit, non-pref),
  BAR1 256 MiB @ e0000000 (64-bit, pref), BAR3 32 MiB @ f4000000 (64-bit,
  non-pref), BAR5 I/O 128 B @ e000, expansion ROM 128 KiB.
- 2026-11-01, `/sys/kernel/iommu_groups`: IOMMU group 2 = {00:01.0 (root
  port), 01:00.0}. The card is the only endpoint in its group.
- 2026-11-01, `/sys/bus/pci/devices/0000:01:00.0/reset_method`: `bus` only
  (no FLR, as expected for the G92). HANDOVER.md §4.4: vfio-pci will use a
  secondary-bus reset on open/release unless reset_method is cleared.
- 2026-11-01, nouveau's boot log (`journalctl -k`): VBIOS 62.92.89.00.07,
  1024 MiB GDDR3. No display attached at that boot ("Cannot find any crtc
  or sizes").
- 2026-11-01, `nvapeek` under nouveau (`ref/dumps/2026-11-01-after-modeset.txt`):
  **BOOT0 = `092a80a2`**, chipset 0x92: the G92b reports 0x92 (ctxprog.md
  "To verify" step 1). **0x1540 = `f30f00ff`**: `(live ^ 0x030f00ff) &
  0x03ff03ff == 0`, so the committed context program's unit-mask input is
  right (step 2); bits 28-31 (UNK28, UNK29, VDEC, UNK31) are set and outside
  the generator's mask. **0x10020c = `40000000`** (1 GiB VRAM). PMC_ENABLE
  0x200 = `dff3d113` in that state. All 38912 registers of nv50tool's dump
  ranges read without an nva error.
- 2026-11-01, display: the monitor (analog, through a DVI-I-to-VGA adapter on
  connector DVI-I-1) answers DDC but sends no EDID, and nouveau's DAC load
  detection does not see it. Forced with `echo on > /sys/class/drm/card1-DVI-I-1/status`
  (nouveau picks the analog encoder for a forced DVI-I, nouveau_connector.c:838),
  nouveau sets 1024x768 on it and the monitor syncs.
- 2026-11-01, `kmscube -D /dev/dri/card1` under nouveau: Mesa 26.0.8 reports
  renderer "NV92", OpenGL ES 3.0; the cube renders on the analog output.
  `ref/dumps/2026-11-01-after-3d.txt` is the dump after it exited; against
  after-modeset 600 PGRAPH, 135 PDISPLAY, 5 PFIFO, 5 PTIMER, 2 PBUS, 1 PFB
  registers differ.
- 2026-11-01, **reading nv50tool's dump ranges raises PBUS MMIO read faults**
  (nouveau logs `bus: MMIO read of ... FAULT at 1000xx`, bus/nv50.c:63,
  rate-limited to 10 lines). The logged addresses are all in PFB
  0x100000-0x100fff (two runs: 0x100010, 0x100044-0x100064, 0x100050,
  0x100060, 0x100070, 0x10008c, 0x100094, 0x1000a4, 0x1000bc, 0x1000d0,
  0x1000e8, 0x100100); the log is a sample (the handler reports the address
  latched in 0x9084 when it runs), so the full set is unknown. Faulting reads
  return 0 to nvapeek. Benign under nouveau (it acks 0x1100 bit 3; kmscube
  ran normally afterwards). Open: the exact set, and what `nv50tool dump`
  does about it (questions.md).
- 2026-11-01, nouveau unbind (`driverctl set-override ... vfio-pci`) logs
  `fifo: CACHE_ERROR - ch 1 [(udev-worker)] subc 4` for methods 0x0000
  (data 0x74c1), 0x0180, 0x0184, 0x0188: nouveau's own kernel channel on its
  way out, not our code. The card then sits on vfio-pci in D0.
- 2026-11-01, **mmiotrace through `cat trace_pipe` loses data silently** on
  this kernel (7.0.0-42-generic): a 1.42M-line trace of nouveau binding plus
  kmscube had 3701 records cut mid-line with the following text missing, and
  no "Lost N events" MARK. Seen first as nouveau's context-program upload
  showing 142 of 259 words: the 142 equal `nv92_ctxprog[]` word for word at
  their positions, the gaps are contiguous (words 51-143 and 236-259) and sit
  at a cut line, so this is trace loss, not a different program. Raw file
  kept as `~/nvlegacy-traces/2026-11-01-nouveau-bind-warm.LOSSY-trace_pipe.mmiotrace`,
  not usable as a reference. `tools/linux/mmiotrace-nouveau.sh` now reads the
  non-consuming `trace` file once after the run instead. Also seen in that
  trace: nouveau uploads the context program when kmscube first uses PGRAPH,
  not at bind (the upload is after the "kmscube start" marker).
- 2026-11-01, **nouveau uploads exactly `nv92_ctxprog[]`** (ctxprog.md "To
  verify" step 3): in a complete mmiotrace (2066279 events, 0 overrun, 0
  dropped; converted with phase markers as
  `ref/dumps/2026-11-01-nouveau-bind-warm.trace.xz`) nouveau writes
  0x400324 = 0, then 259 words to 0x400328, identical in order and value to
  `build/ctxprog/harness --writes`. The upload comes after the "kmscube
  start" marker. Trace taken with the card POSTed and previously driven by
  nouveau ("warm"), so it has no VBIOS init-script execution.
- 2026-11-01, **over VFIO, `NV50_DEBUG=1 build/nv50tool info`** (as user,
  /dev/vfio/2 owned via udev): BOOT0 `092a80a2`, chipset NV92, VRAM
  1024 MB (usable 1022), BAR1 256 MB, exit 0.
- 2026-11-01, **vfio-pci's bus reset does not reset the GPU core**: every
  open/release of the device logs `vfio-pci 0000:01:00.0: resetting` /
  `pcieport 0000:00:01.0: unlocked secondary bus reset` (1.1 s). Across those
  resets PTIMER kept counting (0x33356c29fa0 -> 0x33854ae0f80 = 21.4 s, the
  wall-clock interval), PMC_ENABLE stayed nouveau's `dff3d113`, PFB 0x100200
  = `01001000`, 0x100204 = `01559000`, 0x10020c = `40000000`. The POST
  state (memory controller trained) survives VFIO; `reset_method` need not be
  cleared (HANDOVER.md §4.4). Not yet seen: a card that nouveau never
  touched since power-on.
- 2026-11-01, after nouveau's unbind 0x1708 = 0 and 0x170c = 0 (BAR1/BAR2
  VM off, nouveau bar/nv50.c:61/:81), 0x1700 = `00003fd0`. **`nv50tool
  vram-test`**: 1 MiB at VRAM 0x1000000 through linear BAR1, 0 mismatches,
  no DMAR/AER lines. First write to the card by our code.
- 2026-11-01, **VBIOS image** via `build/nv50tool rom` (PROM through BAR0,
  over VFIO, without nouveau's 0x50 bit-0 step): signature 55 aa, 119 blocks
  = 60928 bytes (nvbios: size 0xee00), checksum 0, PCIR 10de:0615 last-image,
  code type x86, date string 08/19/09, version 62.92.89.00.07 (nouveau),
  subsystem 1462:1543. sha256 of the 64 KiB dump
  `a05ecbcc6cc0240f7d0dbb39f949e1180ab0cc540b1da166c5c6a8c743f41f3c`. Kept
  at `~/win98/gts250.rom`, not in git (HANDOVER.md §9.3). DCB 4.0: DVI-I
  connector 0 = ANALOG (OR 1) + TMDS (OR 0) on I2C 0, connector 1 = ANALOG
  (OR 2) + TMDS (OR 1) on I2C 1.
- 2026-11-01, **the card's option ROM does not finish in the passthrough VM
  when the card was POSTed before** (by firmware/nouveau, then vfio's bus
  reset, which does not reset the core): `tools/vm/vbe-modes.sh` (QEMU
  10.2.1, SeaBIOS 1.17.0, x-vga=on, romfile = our dump) stops after SeaBIOS
  "Running option rom at c000:0003"; three runs, 120 s, 60 s and 600 s, no
  GRUB output. The ROM does run: afterwards PTIMER had restarted and
  PMC_ENABLE read `c0110111`, and the card still answered `info` normally.
  A 40 s QEMU trace (x-no-mmap, vfio_region_*/vfio_vga_*/nvidia quirks)
  shows progress, not one tight loop: long runs of VGA register reads (0x3cc,
  CR22, CR4B; ~250k per burst), between them BAR5-window accesses to PMC,
  PFB/PLL and PTIMER registers, then PDISPLAY 0x619xxx/0x61cxxx, at the end
  DAC 1 (0x61a804/808/80c/868) and 0x619e48. SeaBIOS log kept as
  `~/nvlegacy-traces/2026-11-01-vbe-warm-hang.seabios.log`. Untested
  hypothesis: a second POST of a warm card hangs; next test is a cold card
  (host reboot with the vfio-pci override, so nothing POSTs it first).
  **Superseded by the iGPU VGA I/O finding below: warm or cold does not
  matter.**
- 2026-11-01, host (not the card): **Ubuntu 26.04's driverctl 0.115-2build1
  installs its udev rule and unit at `/` instead of under /usr/lib**
  (`dpkg -L driverctl`: `/rules.d/05-driverctl.rules`, `/driverctl@.service`,
  `/vfio_name`), so a saved override (`/etc/driverctl.d/pci-0000:01:00.0` =
  vfio-pci) is not applied at boot: after a reboot nouveau bound the card
  again (12:02:53). Even when the hook works it runs from the udev event
  after module autoload, so it cannot keep nouveau from touching the card
  first. The udev rule giving /dev/vfio/2 to the user works but systemd-udevd
  warns that device ownership by a non-system user is deprecated.
- 2026-11-01, `nv50tool info` after a host boot in which nothing loaded a
  driver for the card: **the UEFI firmware does not POST the GTS 250** (the
  ROM has only a legacy x86 image): VRAM size reads 0 (0x10020c = 0), PTIMER
  0 and stopped, PMC_ENABLE `40030000`, PFB 0x100200-0x10020c all 0. `info`
  still exits 0 in that state. The VM's option ROM run afterwards (which
  crashed in its display part, see next item) left PFB exactly as nouveau
  sets it (`01001000`, `01559000`, `40000000`), PTIMER running, PMC_ENABLE
  `c0110111`.
- 2026-11-01, **cause of the option-ROM failures in the VM: the host iGPU
  decodes the VM's VGA I/O.** With the iGPU (00:02.0, i915) at PCI COMMAND
  `0407` (I/O decode on), sampled with lspci during a VM run: iGPU `I/O+`
  throughout, GTS 250 `I/O+ Mem+`, root port 00:01.0 BridgeCtl `VGA+`. i915
  reports "decodes=none" to the VGA arbiter, so the arbiter never turns the
  iGPU's I/O off, and per i915's own comment (display/intel_vga.c:133) the
  iGPU takes any VGA I/O access while its I/O decode is on. The NVIDIA ROM
  then reads Intel values from 0x3c0-0x3df: it looped (warm card, monitor
  attached) or ran off into empty memory (cold card; warm card without
  monitor; KVM "emulation failure" at EIP 0xa0000 / 0x9ffff), never
  returning to SeaBIOS. With `setpci -s 00:02.0 COMMAND=0406` (I/O decode
  off, everything else unchanged; host desktop unaffected) the same ROM, on
  a warm card, finished and GRUB printed the mode list 12 s after start.
  `tools/vm/igpu-vga.sh` now does this around every VM run.
- 2026-11-01, **VBE mode list** (`ref/dumps/2026-11-01-vbe-modes.txt`, GRUB
  `videoinfo` in the passthrough VM, our ROM dump as romfile): VBE 3.0, OEM
  software rev 98.146 (= 0x62.0x92), total memory 14336 KiB as reported by
  VBE. 30 modes: 8 bpp paletted 320x200 (0x130), 320x240 (0x134), 320x400
  (0x131), 640x400, 640x480, 800x600, 1024x768, 1280x1024, 1600x1200; 4 bpp
  planar 800x600, 1024x768, 1280x1024; 16 bpp 5:6:5 and 32 bpp 8:8:8:8 at
  320x200, 320x240, 320x400, 640x400, 640x480, 800x600, 1024x768,
  1280x1024, 1600x1200. No 512x384, no 15 bpp (5:5:5), no 24 bpp packed.
- 2026-11-01, **our bring-up on the card (HANDOVER.md §5.2), first run, card
  POSTed by its own option ROM in the VM, NV50_DEBUG=1, kernel log clean
  (no DMAR, no AER)**: `nv50tool init`: instmem 32 MiB at VRAM 0x3df00000
  (the top 1 MiB left to the VBIOS), BAR3 VM over it, BAR1 VM with a 16 MiB
  identity window, ctxprog uploaded (259 words), context 66700 bytes,
  PMC_ENABLE ends at `dff3d113` (nouveau's value too). `chan-test`: channel
  1 (inst 0x3fbbf000), M2MF 5039 / 2D 502d / 3D 8297 bound on subchannels
  0/1/2, fences 1-3 written by the 3D class's QUERY_GET. `fill-test`:
  256x64 A8R8G8B8 surface, rect (16,8)-(200,40), every pixel of the
  surface checked, 0 wrong: **the 2D RECTANGLES second corner (x1, y1) is
  exclusive** and nothing outside is touched. `copy-test`: 200704 bytes
  through M2MF in two chunks, 0 wrong words, no DMAOBJ_LIMIT fault with the
  notifier ctxdma as configured (bringup.md finding 8). No interrupt lines
  logged during the four tests (no PNVIO/GPIO storm).
- 2026-11-01, from nouveau's trace: reads of 0x32ec return the run-list
  length (0, 1, 2), consistent with rnndb's LEN 11:0; neither bit 8 nor
  bit 12 was ever seen set (the commit was always done by the first poll),
  so which bit means "pending" is still open. `rsvd_head`/`rsvd_tail` are
  constants in nouveau (ram/ramnv50.c:546-547: 256 KiB, 1 MiB), not read
  from the card; ours are the same.
- 2026-11-01, **`nv50tool stress` on the card** (tools/linux/stress.c, after
  an independent review): `stress 60 1 0` (no faults): 608 rounds, ~8000
  fills/blits/M2MF copies/fence bursts on 3 worker channels plus 33390
  fences, 516 full verifications against the CPU reference, 103 wraps of the
  4 KiB ring, 19 channel re-creates, 38 BO re-allocations (VA reuse), all
  correct, no DMAR/AER. `stress 60 2 1` (faults on): the same plus 25
  injected faults, each as expected: 9 CACHE_ERROR (decoded as `subc 5 mthd
  0100`, the method we sent: **the PFIFO cache array is at 0x90000 on G92**,
  nouveau's NV40 path, bringup.md open question), 8 DMA_PUSHER INVALID_CMD
  (channel killed), 8 M2MF writes to VA 0x1000 (`fb: trapped write at 1000
  ... M2M_OUT ... PT_NOT_PRESENT`, TRAP_M2MF, channel continued); workers
  unaffected. **Engine-context word 3 is accepted** (bringup.md finding 1):
  4 channels with PGRAPH contexts switching for 2 minutes, no trap other
  than the injected ones. **GR and PFIFO TLB flushes are enough for VA
  reuse** (76 re-allocations, verified).
- 2026-11-01, **1 h stress clean on the card**: `nv50tool stress 3600 3 1`
  (14:38-15:38): 36404 rounds, 123733 fills, 123002 blits, 122773 M2MF
  copies, 122803 fence bursts (2028957 fences), 30719 full verifications
  against the CPU reference (1221 Mpx drawn, 3849 MB copied), 6266 wraps of
  the 4 KiB ring with 15154 waits for the GPU, 1138 channel re-creates, 2275
  BO re-allocations, 1517 injected faults (506 CACHE_ERROR, 506 DMA_PUSHER,
  505 M2MF VM faults) each handled as intended; the only error lines are
  those faults' own logs (505/506 of each kind); exit 0, no DMAR/AER. Log:
  `~/nvlegacy-traces/2026-11-01-stress-1h.log` (not in git, 10622 [E] lines).
- 2026-11-01, **`nv50tool sysmem-test` on the card**: M2MF 200704 bytes from
  pinned host memory (IOVA 0x100001000, GPU VA 0x20002000, aperture 2) to
  VRAM and back to host memory, 0 wrong words; the GPU fetched a 23-word
  pushbuffer segment from host memory (IOVA 0x100063000) and executed it
  (64x32 fill, fence), 0 wrong pixels; no DMAR faults.
- 2026-11-01, **Windows 98 SE on the GTS 250 through passthrough**
  (`tools/vm/run-win98.sh`, iGPU VGA I/O off): boots on the card's VGA BIOS
  (16-colour VGA driver first), guest restarts re-POST the card fine, VBEMP
  (VBE miniport) runs 1024x768x32 on the card's own VBE BIOS; depths offered
  2/16/256/16-bit/32-bit, no 24-bit, matching the VBE mode list. Windows
  names the monitor "EV2436W" (EIZO) from the EDID read through the VBIOS
  (VBE/DDC), although nouveau reported "DDC responded, but no EDID" for the
  same monitor on DVI-I-1: the analog/digital DDC handling on the DVI-I
  connector differs between the two (open, matters for native modesetting).
- 2026-11-01, vmdisp9x's VESA driver (vesamini, built unchanged from
  ref/vmdisp9x @ 767761d) fails on the GTS 250 in the passthrough VM where
  VBEMP works on the same VBE BIOS: only 4/8/16 bpp offered, VGA fallback,
  "adapter type is incorrect" after choosing 16 bpp 1024x768
  (docs/toolchain.md). ~~Open, first item for phase 2.~~ Resolved the same
  day: not the card. The Open Watcom 2.0 build of vesamini.drv has a fixup
  into a segment missing from its segment table, so KERNEL refuses the
  module before DriverInit runs (BOOTLOG.TXT `LoadFail = vesamini.drv
  Failure code is 0000`; docs/toolchain.md "16-bit NE fixups").
- 2026-11-01, **vmdisp9x's vesamini works on the GTS 250** once that one
  fixup is retargeted (debug build, VxD log on COM1, DRV log on port 0xE9):
  the VxD finds VBE 3.0 with 27 LFB modes (8/16/32 bpp, 320x200 to
  1600x1200, LFB at guest-physical 0xFB000000) and maps the 14 MB the BIOS reports as
  TotalMemory (as in ref/dumps/2026-11-01-vbe-modes.txt; the "real_memory=32 MB"
  in its log is vesamini's own VRAMLimit). The 16-bit desktop at boot runs on
  VBE 0x112 (640x480x32; vesamini always programs a 32-bpp VBE mode and
  shows other depths through its converted system-memory shadow, pitch 1280),
  1024x768x32 switches without a restart (VBE 0x118, pitch 4096), MTRR
  write-combining over the LFB. Verified on the monitor through the webcam
  and in both logs. So the card's VBE BIOS works as a fallback modesetter
  for a vmdisp9x-style driver; verified: 32-bpp VBE modes at 640x480 and
  1024x768 (8/16-bpp VBE modes not exercised: vesamini prefers 32 bpp, and
  this BIOS has a 32-bpp mode at every resolution it lists).
  Open: with vesamini active the guest never finishes shutting down. The
  DRV's `Disable` runs (0xE9 log), then the screen stays black, the VxD's
  System_Exit handler never logs, VMM keeps running (EIP moving in VMM code,
  `info registers`), no ACPI power-off after 4 minutes. Shutdowns with
  vga.drv or VBEMP active power off. Not diagnosed (vmdisp9x's code, not
  ours), but our VxD/DRV need the same return to VGA at shutdown, so test
  shutdown early.
- 2026-11-01, **nv50core.vxd (milestone V1) on the GTS 250** in the Win98 SE
  VM (snapshot p2-base, VBEMP 1024x768x32): loaded dynamically by
  `tools/win98/nvinfo` (control messages 0x1B, 0x23, 0x1C as expected), TSC
  calibrated at 3202 MHz against Get_System_Time, card at PCI 00:03.0
  10de:0615 (command 0107, IRQ line 11), BAR0 fc000000 16 MB, BAR1
  e0000000 256 MB, BAR3 fa000000 32 MB (guest-physical), all three mapped
  with _MapPhysToLinear; PMC_BOOT_0 092a80a2, VRAM 1024 MB; from ring 3
  GET_INFO and REG_PEEK agree (0x1540 f30f00ff, PFB_MEM_AMOUNT 40000000,
  PMC_ENABLE c0110111, 0x1700 = 00003ff0, BAR1/BAR3 VM registers 0x1708 and
  0x170c both 0: the VBIOS leaves BAR1 a linear window). Unloads cleanly;
  three load/unload cycles got the same linear addresses. VBEMP's desktop
  unaffected (engines not initialised in V1).
- 2026-11-01, **phase-2 first milestone: our blits on the monitor.**
  `tools/win98/nvblit` through nv50core.vxd in the Win98 VM (VBEMP
  1024x768x32 desktop): the VxD initialises the engines on the first
  CHAN_CREATE (no IRQ, polled fences; instmem 32 MiB at VRAM 3df00000, BAR1
  VM with a 16 MiB identity window, ctxprog 259 words, context 66700 bytes,
  PMC_ENABLE dff3d113) and maps VRAM [0, 16 MiB) at GPU 4000000000 as the
  VBE scanout; nvblit writes the pushbuffer in ring 3 (pb.c, pb_nv50.c),
  kicks through SUBMIT, waits with FENCE_WAIT (each fence 0 ms): three
  128x128 solid bars (2D engine fills) and a screen-to-screen 2D blit of the
  first bar, all 4 x 16384 pixels right when read back through BAR1, and on
  the monitor (webcam, 22:21). VBEMP keeps drawing through BAR1 during and
  after (identity window, then BAR1 back to linear on unload); two runs, two
  inits, two clean unloads. Ring 3 can read and write the channel control
  page (BAR0 mapping at e61c2000, IsBadRead/WritePtr), so direct IB_PUT
  kicks from clients are possible. Caveat for screen tests: a console
  tool's own window is repainted over the drawing when it closes; run them
  with `start /m`.
- 2026-11-01, **D0: 16-bit callers reach nv50core.vxd** (drv16/README.md):
  with the VxD held loaded by `nvinfo /hold`, the Win16 program
  `tools/win98/pm16test` gets the PM API entry 003b:03e2 from INT 2Fh
  AX=1684h BX=4E35h (the device id now in the DDB) and calls GET_INFO and
  REG_PEEK(0) with 16:16 pointers (EAX = code, ECX/EDX = in/out): api 2,
  NV92, boot0 092a80a2, 1024 MB, BAR1 linear 831cb000 (the linear address
  differs per boot: 8312a000 in the earlier boot), PMC_BOOT_0 092a80a2.
  The VxD translates the pointers with _SelectorMapFlat. Control messages
  seen besides 0x1B/0x23/0x1C: 0x0F, 0x1D, 0x1E, 0x20, 0x21, 0x33 (thread
  and process notifications, numbers as in vxd/vmm9x.h's table).
- 2026-11-01, **VBE from 16-bit protected mode through DPMI works**
  (`drv16/vbe.c` via `tools/win98/vbetest`, a Win16 app: INT 31h AX=0300h
  INT 10h, GlobalDosAlloc buffer): VBE 3.00, TotalMemory 14336 KiB, the
  same 27 LFB modes vesamini's VxD found, LinBytesPerScanLine = width x
  bytes per pixel everywhere (640x480x32: 2560 ... 1600x1200x32: 6400).
  **Open:** every mode's PhysBasePtr is 0xFB000000, which is inside the
  guest's BAR3 (0xFA000000, 32 MB) at +16 MB, not BAR1 (0xE0000000, 256
  MB). vesamini drew through 0xFB000000 and nvblit through the GPU at
  VRAM 0 / BAR1 offset 0, and both showed on the monitor, so in the
  VBIOS's state that part of BAR3 apparently aliases VRAM 0; after
  nv50_core_init (BAR3 VM over instmem) it should not, yet VBEMP's
  repaints after nvblit looked right. To check with REG_PEEK/BAR reads;
  nv50.drv uses BAR1 (GET_INFO bar1_lin), the proven path.
- 2026-11-01, **nv50.drv (D1, unaccelerated) runs the Win98 desktop on the
  GTS 250**: installed from drv16/nv50.inf (matched by PCI id, no "closer
  match" question), nv50core.vxd loads at boot as the display's minivdd
  (control messages 0x1B, 0x22, 0x02, 0x03, ...), DriverInit gets GET_INFO
  through the PM API, 27 VBE modes through DPMI, the framebuffer selector
  over BAR1 (DPMI-built: 1077, base 80038000, limit 0075ffff), VBE mode
  0x118 for 1024x768x32, the DIB engine draws everything. Display
  Properties: "EV2436W on NVIDIA GeForce GTS 250 (nvlegacy)", 16/256/16-bit/
  32-bit offered; switch without restart to 800x600x16 (VBE 0x114, pitch
  1600) and back, both through ReEnable. **Shutdown powers off** (DRV
  Disable, then the VxD's System_Exit 0x05 and System_Exit2 0x25), unlike
  vesamini. First attempt: exception 0D in the DIB engine at its first
  drawing, with the framebuffer selector made by KERNEL's AllocSelector(0)
  + SetSelectorLimit (limit above 1 MB); DPMI 0000h/0007h/0008h fixed it.
  Snapshot `nv50-d1`. Same session, later: 640x480x8 (VBE 0x101, palette
  through the VGA DAC ports in the VBE mode: colours right, which answers
  questions.md's DAC item for 8 bpp), 1600x1200x32 (VBE 0x14A, pitch 6400),
  and a full-screen DOS box round trip (SwitchToBgnd, text mode, back
  through RestoreDesktopMode and a repaint) all work. The 1600x1200x32 mode
  set took about a minute: the VBIOS clears the framebuffer with `rep stosw`
  through the banked 64 KB VGA window (C000:4535), and under passthrough
  QEMU traps every one of those writes; nv50.drv now sets VBE bit 15 (keep
  memory) and lets GDI repaint.
- 2026-11-01, **nv50.drv D2: the driver's own GDI channel draws on the
  screen.** At Enable, nv50.drv calls CHAN_CREATE through the PM API (the
  first client request, so the VxD brings up the engines then), gets
  channel 1 with a 64 KB pushbuffer, gives the pushbuffer, IB ring,
  control page and fence page a DPMI selector each, and writes methods
  with pushbuf/pb.c itself (16-bit, far pointers). A 2D fill of the whole
  1024x768x32 screen with 0x123456, fenced, read back through the
  framebuffer selector at pixel 0,0: `00123456, want 00123456: ok`; GDI's
  repaint afterwards looked normal on the monitor. First attempt: fatal
  exception 0B at 031F:0F6A, pb.c's write barrier `lock or dword ptr
  [esp], 0` in 16-bit code (ESP's upper half undefined there); the 16-bit
  build now locks a word in DS instead.
- 2026-11-01, a VBE mode set (0x118, keep-memory bit) leaves 0x1700
  (PRAMIN window) and 0x1708/0x170c (BAR1/BAR3 VM: 80000422/80000420) as
  they were: logged by nv50.drv around the VBE call (REG_PEEK), in a boot
  where the previous VM run's setup was still in place (vfio's bus reset
  does not reset the core, see above). One mode, one sample; the BAR3
  alias question in questions.md stays open.
- 2026-11-02, **nv50.drv D3 (first part): GDI's BitBlt on the GPU.**
  BLACKNESS, WHITENESS, PATCOPY with a solid brush and screen-to-screen
  SRCCOPY go through the GDI channel; the rest goes to the DIB engine.
  The self-test at every Enable passes on the card: fill, a copy 32 px to
  the right over its own source and a copy one row down over its own
  source come out right, so SET_PIXELS_FROM_MEMORY_SAFE_OVERLAP (Mesa's
  hwctx value) handles overlapping blits in hardware. Booting to the
  desktop, typing 40 lines into Notepad, paging, and moving the window:
  4085 GPU fills and 11 copies, every one waited for in under 5000 fence
  polls, nothing on COM1, the screen right on the monitor.
- 2026-11-02, **16-bit stores to the channel control area hang the
  pusher (DMA_PUSHER IB_EMPTY).** The first D3 runs stopped after 6 to 33
  kicks: `fifo: DMA_PUSHER ... (err: IB_EMPTY)`, DMA get == put at the end
  of the last good segment (word counts match exactly), i.e. the pusher
  fetched an IB entry of length 0 (envytools dma-pusher.rst: "An attempt
  to submit IB entry with length zero will raise DMA_PUSHER error of type
  IB_EMPTY"), and the IB slots past the last entry written are zero
  (CHAN_CREATE zeroes the ring). Not the cause: a BAR1 read-back before the kick
  (nouveau's WRITE_PUT), then g84_bar_flush (0x070000) before the kick;
  the hang stayed with both. The cause: wcc compiled the 32-bit IB_PUT
  store as two 16-bit stores, and the control area takes only 32-bit
  accesses (envytools: "Everything in the area should be accessed as
  32-bit integers"). With one 32-bit `mov` (pb.h PB_WR32) the hang is gone
  (the run above). docs/toolchain.md "16-bit code that talks to the GPU".
  Earlier, the driver's own 2 s timeout (BIOS tick count) had reported
  only "fence wait timed out": waits now fall back to the core's
  FENCE_WAIT, which dumped PGRAPH/PFIFO and found the DMA_PUSHER error.
- 2026-11-02, guest restarts (Start > Restart, six in a row) with the
  GDI channel open: each boot's VxD brings the engines up again over the
  previous boot's state (vfio does not reset the core) and opens the
  channel; the two boots with the 32-bit fix passed the self-test (the
  earlier failures were the IB_EMPTY bug above, not the restart).
- 2026-11-02, D3 at every depth: live switches 32 -> 16 -> 8 -> 32 bpp at
  1024x768 (VBE 0x117, 0x105, 0x118); the self-test passes in each
  (`accel: self-test 1024x768x16: ok`, `...x8: ok`) and the desktop looks
  right. Full-screen DOS box at 8 bpp and back with the GDI channel open:
  SwitchToBgnd waits for the GPU, RestoreDesktopMode sets VBE 0x105 again,
  the self-test after it passes, palette right. Open (also in D1, so not
  acceleration): back in its window, the DOS box shows its text from
  before the full-screen part (the `ver` typed there is missing) plus a
  stray text cursor; probably the windowed DOS box's copy of the text
  screen, which needs mini-VDD support our VxD does not have yet.
- 2026-11-02, **gdibench, first numbers** (tools/win98/gdibench, 1024x768x32,
  GPU drawing on, then off through nv50.drv's escape 0x4E35; per
  operation): fill 64x64 39 us vs 163 us (x4); fill 512x512 175 us vs
  10.2 ms (x58); full-screen scroll by 8 px 382 us vs **1.04 s** (x2731);
  not accelerated yet, so equal: PATINVERT 256x256 87.6 ms, text 60
  characters 32 us transparent / 170 us opaque, memory->screen 256x256
  2.6 ms, screen->memory 256x256 78 ms. So CPU writes to VRAM through BAR1
  run at about 100 MB/s (25 Mpix/s at 32 bpp) and **CPU reads at about
  3 MB/s** (about 1.3 us per 32-bit read under VFIO): every operation where
  the DIB engine reads the screen (destination ROPs such as PATINVERT,
  screen->memory, the software cursor's save-under) is very slow, and
  moving it to the GPU is what counts. BitBlt fallbacks during
  ordinary use (boot, Start menu, Explorer, Notepad, first 512 GPU
  operations): destination not the screen 813, memory->screen SRCCOPY
  162, other ROPs 151 (0x5A PATINVERT 110, 0x88 16, 0xBB 13, 0x66 8, 0xB8
  4), patterned brushes 8; 150 ExtTextOut calls on the screen.
- 2026-11-02, **D3: any ROP3 and any brush on the GPU, checked pixel for
  pixel against the DIB engine.** `gdibench check` (25 cases: BLACKNESS,
  WHITENESS, DSTINVERT, PATCOPY/PATINVERT with solid, hatched, mono-bitmap
  and colour-bitmap brushes, brush origins 3,5 and 1,6, 1x1 and 1x60
  rectangles, overlapping screen-to-screen SRCCOPY both ways, SRCINVERT,
  SRCAND, SRCPAINT, NOTSRCCOPY, MERGEPAINT, MERGECOPY and 0xB8074A with
  solid and colour patterns): 24 cases drawn by the GPU and **0 pixels
  different from the DIB engine at 8, 16 and 32 bpp** (1024x768). The 25th,
  a hatched brush on a transparent background, stays in software by
  design. What the hardware and the DIB engine do, as confirmed by that:
  the 2D engine's ROP register (OPERATION_ROP) takes Windows ROP3 codes
  as they are, also on 8 bpp palette indices (R8_UNORM); the DIB engine
  realises brushes with the brush origin already applied and rows
  top-down, so PATTERN_OFFSET stays 0; dp*BrushMono rows are 4 bytes,
  most significant bit leftmost (PATTERN_BITMAP_FORMAT CGA6); for a brush
  from a 1 bpp bitmap, 0 bits take the DC's text colour and 1 bits the
  background colour; the colour cells dp*BrushBits load into
  PATTERN_X8R8G8B8 / R5G6B5 / Y8 unchanged. dp*BrushBpp is a format code:
  32 and 8 in those modes, **20 in the 5-6-5 16 bpp mode** (flags then
  0x81, COLORSOLID plus a bit 0x80 the DDK does not name). gdibench at
  32 bpp: PATINVERT 256x256 87.8 ms -> 169 us (x519).
- 2026-11-02, **D3: GPU work runs asynchronously.** An operation waits
  for its fence only if the software cursor's rectangle meets it (the
  DIB engine draws the cursor back at EndAccess); otherwise the next CPU
  access waits (deBeginAccess, MoveCursor/SetCursor/CheckCursor, mode
  set, DOS box, Disable). `gdibench check` still 24 GPU cases, 0 pixels
  off. 64x64 fills 31 -> 23 us per call (the rest is the Win32-to-GDI16
  path, the pushbuffer writes through BAR1 and the kick); large
  operations unchanged (GPU-bound). Observation, not explained: CPU
  drawing right after GPU drawing is slower for a while. Transparent
  text (2000 calls, never touching the GPU) took 95-103 ms right after
  the GPU PATINVERT test against 77 ms after the CPU one, independent of
  the driver's GPU switch (a test with the switch off placed there was
  as slow), and equal again one test later; run-to-run spread is about
  15 %. Hypothesis, unverified: the GPU's MMU/TLB state after the 2D
  engine worked through the framebuffer's channel mapping makes the
  CPU's BAR1 writes pay page-table walks.
- 2026-11-02, **SaveScreenBitmap on the GPU** (DDI ordinal 92, new export;
  GDIINFO RC_SAVEBITMAP in every mode). USER calls it for menus, the Run
  dialog and other CS_SAVEBITS windows: save (0) when the window appears,
  restore (1) with the same rectangle when it goes, discard (2) when the
  area underneath changed. The driver copies the rectangle to the same
  x, y + screen height in the off-screen rows of the scanout window (core
  GET_INFO fb_gpu_size, new, 16 MB: 4096 rows at 1024x768x32) and back,
  so no CPU reads of VRAM. Seen on the card: Start menu 193x342 saved and
  restored, its Programs submenu's save refused while the first was held
  (USER then used its own way, correct on screen), Run dialog 347x163,
  Notepad's Edit menu over 12 lines of text restored exactly. gdibench
  check unchanged (0 pixels off).
- 2026-11-02, 1600x1200x32 (VBE 0x14A, pitch 6400): the first switch
  there failed nv50.drv's own self-test, not the GPU: its read-back covers
  the first 64 KB of the screen only, and rows 10 to 13 lie beyond that at
  this pitch, so acceleration switched itself off and the desktop ran on
  the DIB engine (correctly). The test now uses rows 0 to 5; with it, the
  self-test passes at 1600x1200x32, `gdibench check` there is 24 GPU
  cases with 0 pixels off, and the Start menu (SaveScreenBitmap, 1421
  off-screen rows at this pitch) restores cleanly.
- 2026-11-02, **BAR1 write-combining through PAT: CPU writes into VRAM
  about 25x faster.** Windows 98's MTRR.VXD (VxD 004Ah,
  MTRRSetPhysicalCacheTypeRange FRAMEBUFFERCACHED, as display drivers use
  it) answers STATUS_NOT_SUPPORTED (c00000bb) on this AMD host; it was
  written for Intel P6 CPUs, and guest MTRRs would not reach the hardware
  under AMD nested paging anyway. The VxD therefore sets PAT entry 4 to
  WC and bit 7 in BAR1's 4 KB PTEs (Win98 never sets that bit; every PTE
  was first checked to map BAR1's physical page; page directory reached
  through CR3 and _MapPhysToLinear). The PAT MSR read 0007010600070106
  before (entry 1 already WC, not the reset value WT). gdibench, CPU path
  (the DIB engine), before -> after: fill 64x64 163 -> 8 us, fill 512x512
  10.3 ms -> 360 us (726 Mpix/s, about 2.9 GB/s), opaque text 60 characters
  173 -> 17 us, transparent 38 -> 15 us, memory->screen 256x256 2.6 ms ->
  97 us; reads stay uncached (full-screen scroll in software 1.04 -> 0.52 s,
  screen->memory 78 -> 55 ms). GPU numbers unchanged; a 64x64 GPU fill
  (19 us of CPU time) is now slower than the CPU's. `gdibench check`: 0
  pixels off.
- 2026-11-02, **hang after a full-screen DOS box: interrupt-time code
  destroyed 32-bit registers.** Windows hung (System VM idle in KERNEL,
  VMM looping, GPU idle with everything fetched and done, read through the
  QEMU monitor: fence = IB_GET = IB_PUT, PGRAPH_STATUS 0) after
  RestoreDesktopMode, at random: reproducible on demand, gone once debug
  prints changed the timing. Cause: USER calls MoveCursor/CheckCursor/
  SetCursor at interrupt time, these waited for the GPU, and that wait read
  the fence with pb.h's 16-bit helper, which used EAX/EDX, so the upper
  halves of those registers changed under whatever 386 code was
  interrupted (the DIB engine, KERNEL, the helper's own store sequence).
  The helpers now work in ECX (saved and restored) and change only AX/DX;
  the interrupt-time wait never calls into the VxD. After: three
  full-screen round trips with the mouse moving all the time, each
  followed by SwitchToFgnd and a passing self-test.
- 2026-11-02, GPU cost per small operation: a 64x64 fill takes about
  10 us of CPU time when the GPU is idle, but 18-20 us each when fills come
  back to back (GPU-bound). Not the fence: replacing the 3D QUERY fence by
  the FIFO's REF_CNT counter (method 0x50, read at USER+0x48; envytools:
  the puller waits for the engine to be idle first; nouveau's nv10/nv50
  fence) gave 20 -> 18 us; not the per-operation surface setup either
  (caching it changed nothing measurable). Cause unknown. So pure fills
  (no destination or source read) below 12288 pixels now go to the DIB
  engine, which with write-combining fills at about 2.4 us + n/680 us
  (gdibench: 64x64 now 8 us; 512x512 still on the GPU, 163 vs 361 us).
  REF_CNT is kept as the per-operation fence (2 words, no memory write);
  gdibench check (27 cases) 0 pixels off with it.
- 2026-11-02, what an ordinary session leaves to software (boot, Explorer
  in C:\WINDOWS, its menus, moving a window, Notepad with 25 lines and its
  Edit menu, Alt+Tab, the mouse moving throughout; `gdibench stats`):
  2357 fills and 4 copies on the GPU; to the DIB engine: 3542 small fills
  (by design), 1021 BitBlts between memory bitmaps, 358 memory->screen (271
  at screen depth, 87 from 1 bpp), 1653 ExtTextOut calls; menus 12 saves
  and 12 restores through SaveScreenBitmap; **screen->memory 0**. With
  write-combining all of these are fast, so a GPU path for reading the
  screen back is not needed for the desktop.
- 2026-11-02, **D4: every mode accelerated and identical to the DIB
  engine.** `gdibench matrix` switches live (ChangeDisplaySettings) through
  all 15 modes the driver offers, 640x480, 800x600, 1024x768, 1280x1024 and
  1600x1200 at 8, 16 and 32 bpp, and runs the 27-case check in each: 19
  cases on the GPU (the rest are small fills, by design, and transparent
  hatches), 0 pixels different, in every mode. Two problems the first
  runs found:
  - After a switch from 32 to 8 bpp, DSTINVERT (a ROP without a pattern)
    raised PGRAPH DATA_ERROR 0x38 (undocumented; envytools lists the 2D
    format errors 0x31/0x33/0x34 next to it) on the fill coordinates, with
    the 32 bpp pattern state of before still loaded. A ROP operation in a
    new depth now first loads a neutral mono pattern in that depth's
    format. Side lesson: with no IRQ handler yet, the unacknowledged trap
    stalled PGRAPH until the 2 s wait ran out and acceleration went off;
    the core's FENCE_WAIT then acknowledged it and REF arrived at once.
  - 800x600x8 (VBE pitch 800, the only pitch here that is not a multiple
    of 64) failed the self-test: the overlapping copy downwards came out
    wrong. Mesa aligns linear surfaces to 64 bytes for this hardware. The
    driver now asks VBE 4F06 for a logical scanline of 832 pixels when
    the pitch is not aligned (the VBIOS gives 832 bytes) and reports that
    pitch to the DIB engine; the mode then passes like the others. A
    self-test failure now keeps only that mode in software (the next mode
    set retries), instead of switching acceleration off for good.
- 2026-11-02, **GPU interrupts through VPICD.** nv50core.vxd virtualizes
  the card's INTx (PCI 0x3C: IRQ 11 in the VM) with VPICD_Virtualize_IRQ,
  shareable (vmdisp9x had given up on this, believing VDD owns every PCI
  display IRQ; here VPICD accepted it). The hardware interrupt procedure
  claims an interrupt only when PMC_INTR shows a source, lets the core's
  nv50_intr decode and acknowledge it, then EOIs. Test (`gdibench trap`,
  escape 0x4E38): an invalid 2D OPERATION value (7) makes PGRAPH trap;
  COM1 shows `gr: DATA_ERROR 00000005 [INVALID_ENUM] ... class 502d mthd
  02ac data 00000007`, the REF fence after it passes, acceleration stays
  on, 9.8 ms in all (mostly the serial log). Before, the same kind of trap
  stalled PGRAPH until the driver's 2 s wait gave up. gdibench check right
  after: 0 pixels off.
- 2026-11-02, **D4 soak, 60 minutes, clean.** `gdibench soak 60` at
  1024x768x32 with the cursor visible and moved by the host the whole time
  (QEMU mouse_move every 0.15 s): 2,866,000 random GDI operations (fills of
  every size with solid, hatched, mono and colour brushes, PATINVERT,
  DSTINVERT, screen-to-screen BitBlt with seven ROPs, transparent and
  opaque text, memory->screen); the GPU drew 1,086,673 fills and 564,015
  copies (207,345 of them waited for the cursor), 0 slow waits, 0 cursor
  waits cut short; 59 pixel checks against the DIB engine, 0 bad; 5 live
  mode switches and back (800x600x8, 640x480x16, 1600x1200x16,
  1280x1024x32, 1024x768x8), self-test passing in each; nothing on COM1;
  the desktop right on the monitor afterwards.
- 2026-11-02, **Phase 3 H0: DirectDraw takes our HAL.** `ddtest` at
  1024x768x32: DirectDraw asked nv50.drv for the HAL (DCICOMMAND), loaded
  NV50HAL.DLL (base 0xB0100000, sections shared), called DriverInit with
  the shared block; SetInfo accepted the DDHALINFO built there (27 modes,
  current mode 12); DirectDrawCreate, primary CreateSurface, Lock and
  Unlock returned DD_OK; Lock gave the BAR1 primary (0x80038000, pitch
  4096) and a 32x32 pattern written there read back through GDI, 121 of
  121 sample pixels right. Sequence and runtime details:
  docs/ddi/handoff.md.
- 2026-11-02, **Phase 3 H1: offscreen surfaces in video memory.** nv50hal
  allocates each offscreen surface as a VRAM buffer object of
  nv50core.vxd (pitch-linear, BAR1-mapped, pitch a multiple of 64);
  `ddtest`, 26 checks, 0 failures: surfaces of 300x200 at 8/16/32 bpp,
  1x1 and 2048x2048x32 (16 MB, needs DDCAPS2_WIDESURFACES) written and
  read back through Lock byte for byte; GetAvailableVidMem 240 MB, 64
  surfaces of 256 KB allocated and released without a leak; a surface
  blitted to the primary by DirectDraw's emulation and read back by GDI;
  exclusive full screen at 640x480x8/16/32 and back to 1024x768x32
  through SetDisplayMode, with nv50.drv telling DirectDraw each new mode
  (SetInfo reset from Enable, no DDCREATEDRIVEROBJECT arrives), the
  primary's pitch and format right and a blitted surface byte-exact in
  each. Details: docs/ddi/handoff.md.
- 2026-11-02, **Phase 3 H2 (first half): Blt on the 2D engine.** nv50hal
  has its own channel (channel 2, 256 KB pushbuffer, created by the first
  DriverInit, kept in nv50.drv's shared block) and does colour fills and
  same-format SRCCOPY copies on the 2D engine, clip lists included; caps
  DDCAPS_BLT | DDCAPS_BLTCOLORFILL and the SRCCOPY ROP. `ddtest`
  bltcheck, each case on video memory (the HAL) and on system memory
  (DirectDraw's emulation, the reference), compared byte for byte: 16
  cases (5 fills down to 1x1, 5 copies, overlapping copies in four
  directions, a clipped fill and copy through a two-rectangle clip list)
  plus the primary as source, at 1024x768x32 and 640x480x8/16/32: all
  identical, 0 failures in the whole run. That the GPU did the work, not
  the emulation on video memory: 200 x (fill + copy) of 256x256 took
  6-20 ms on video memory, where an emulated copy would read VRAM at
  about 3 MB/s (about 85 ms per copy). At that size the GPU is not faster
  than the CPU in system memory (5-10 ms): about 50 us per operation, the
  per-operation floor already seen with GDI.
- 2026-11-02, **NV50_2D colour key** (ddtest against DirectDraw's
  emulation, three runs). COLOR_KEY_FORMAT / COLOR_KEY / COLOR_KEY_ENABLE
  are ignored with OPERATION_SRCCOPY (3): one pixel in five, the key
  pixels of the test pattern, came out copied. With SRCCOPY_AND (0) the
  key works and 8/16-bpp results equal the emulation's. At 32 bpp with the
  source described as BGRA8, source pixels whose top byte is 0 vanished
  as well as the key pixels: a key match evidently sets the pixel's alpha
  to 0 and SRCCOPY_AND drops alpha-0 pixels. With the source described as
  BGRX8 and COLOR_KEY_FORMAT_24BPP only the key pixels are dropped and the
  colour bytes equal the emulation's; the top (X) byte of the pixels
  written becomes 0xFF. With COLOR_KEY_FORMAT_32BPP almost nothing was
  written (key alpha 0 against opaque pixels, presumably). The emulation
  compares 32-bpp keys as 24 bits (a pixel equal to the key except for the
  top byte was transparent for both).
- 2026-11-02, **NV50_2D stretched blit sampling** (ddtest: a source that
  holds its own coordinates, stretched by the GPU with five different
  origins and by the emulation, the chosen source pixels compared on the
  host). With point sampling the engine takes source pixel
  floor(SRC + i * DU + 1/2) for destination pixel i (SRC = BLIT_SRC_X,
  DU = BLIT_DU_DX, 32.32): every one of the five origins' results fits
  that. DirectDraw's emulation takes floor((i * sw + e0) / dw) with
  e0 = sw - floor(dw/2) when shrinking (exact for 256->200, 256->150,
  256->100, 255->3) and e0 = floor(sw/2) when enlarging (exact for 100->256
  and 5->41; for 7->255 and 3->37 it chose one pixel lower at one
  position, so its enlarging rule has a detail four cases do not pin
  down). Clipped stretches in the emulation deviate by +-1 from the
  unclipped mapping (DirectDraw splits them into sub-blits with rounded
  source rectangles, presumably). nv50hal uses the two rules with SRC and
  DU rounded up. Where (i * sw + e0) / dw is exactly an integer the engine
  still lands one source pixel lower (seen in one column of 213<-160,
  255<-7 and 37<-3): it evidently truncates the 32.32 values to fewer
  fraction bits, so rounding up by 2^-32 is lost. The emulation lands
  lower at those points too, which is the "one pixel lower" of its
  enlarging rule above: with it the GPU equals the emulation in every
  unclipped 32-bpp case tried, 37<-3 (37 pixels one off) excepted.
  Elsewhere in the emulation: its 16-bpp shrink 200x150 <- 256x256 picks
  source pixels up to 2 away from both its own 8/32-bpp result and ours
  (a 16-bit fast path, presumably), and its keyed shrink of the same
  rectangle stays within one pixel of ours. ddtest's acceptance: every
  pixel within one source pixel of the HAL's rule (ddtest computes it),
  and equal to the emulation at 32 bpp, unkeyed, unclipped.
- 2026-11-02, **Display start in the VBE modes** (tools/win98/dispprobe:
  nv50.drv's escape 0x4E39 calls VBE 4F07, the probe diffs registers
  read through nv50core.vxd and reads the VGA CRTC through ports 3D4/3D5).
  4F07 moves the picture (photographed: start 384 lines down). It keeps
  the start in the VGA CRTC registers in 4-byte units: CR0D bits 7:0,
  CR0C bits 15:8 (standard VGA; envytools' nv_vga.xml calls these
  CURSOR_ADDR) and CR35 bits 23:16 (NVIDIA; read 0 through the ports
  even after writing 0x57 to CR1F). The display engine mirrors the CRTC
  registers byte by byte at 0x619400 + index (rnndb PDISPLAY.VGA.CR):
  start 0 / 1 / 3 / 64 / 65 / 767 lines and 7 pixels at 1024x768x32 read
  0x61940c = 00 / 04 / 0c / 00 / 04 / fc and 0x0700, 0x619434 (CR35 in
  bits 15:8) = 0 / 0 / 0 / 0x100 / 0x100 / 0xb00. Nothing else in
  0x600000-0x61ffff or 0x640000-0x64ffff followed the start (blocks
  reading 0xffffff04, 0x00000004 or 0x0000003f change between reads:
  unclaimed addresses). The head's line counter 0x616340 runs 0..805
  at 1024x768@60 (vertical blank lines 801..32, sync 0..4, nouveau's
  timing registers 0x610ae8.. agree); VGA input status bit 3 (3DA) is
  set 0.7 % of the time (the 5 sync lines). 4F07 with BL=0x80 (set
  during vertical retrace) takes 32 ms a call. A read through the VxD
  (REG_PEEK) takes 1.35 us.
- 2026-11-02, **CRTC start address writes through the MMIO mirror need a
  read in between.** nv50core.vxd's SCANOUT_BASE first wrote CR35, CR0C
  and CR0D as three byte writes in a row: 2 of 20 starts (dispprobe
  write, offsets 0x1000..0x139000) read back with CR0C at an older value
  (0x138000 read 0x100000, 0x133000 read 0x139000, the CR0C of a write
  three earlier) while CR35 and CR0D were right; the wrong value stayed.
  CR0C and CR0D share one dword of the mirror (0x61940c), so a byte write
  evidently merges into a stale copy of the dword when it follows the
  other byte too closely. With a read of each byte after its write (the
  read makes the posted write land) 0 of 20 were wrong and the retry the
  core then does was never needed (nothing on COM1).
- 2026-11-02, **Phase 3 H4: 8-bit palettes.** A DirectDraw palette on
  the 8-bit primary reaches the DAC through DDRAW16 and nv50.drv's
  SetPalette, not through the HAL's palette callbacks (never called, with
  or without DDCAPS_PALETTE/DDSCAPS_PALETTE and a CreatePalette
  callback). Through the DAC ports a 256-entry SetEntries took 8.4 ms
  (768 trapped OUTs in the system VM); nv50.drv now loads the DAC through
  nv50core.vxd (PALETTE_SET, one call writing the display engine's DAC
  mirror at 0x619800): 0.45 ms. `ddtest` at 640x480x8: all 256 entries
  and a 64-entry update read back right through the ports (so the mirror
  is the DAC the display uses); full run 171 checks, 0 failures.
- 2026-11-02, **Phase 3 H3: flips and vertical blank.** nv50hal puts
  flip chains in the VBE window (front at 0, back buffers 64 KB-aligned
  after it) and flips by moving the CRTC start (SCANOUT_BASE); flips
  count as done when the line counter has wrapped since the write or the
  write's frame has ended (frame time from the pixel clock, timed with
  QueryPerformanceCounter). `ddtest`, 0 failures in 167 checks, at
  640x480x8/16/32: after each of 6 flips the start read back from the
  VxD is the memory DirectDraw calls the front buffer (double and triple
  buffering), 120 flips with DDFLIP_WAIT take 2005 ms (59.9 a second,
  the mode's 60 Hz), 60 WaitForVerticalBlank(BLOCKBEGIN) take 1000 ms,
  GetScanLine returns 0..479 and DDERR_VERTICALBLANKINPROGRESS 7-9 % of
  the time (the blank's share of the frame), and releasing the chain
  puts offset 0 (GDI's screen) back. Two driver bugs found on the way
  (docs/ddi/handoff.md): GetTickCount's coarse steps made flips "done"
  inside the frame (78 a second), and a registered FlipToGDISurface
  callback made the runtime skip Flip for later chains.
- 2026-11-02, **Phase 3 H2 done.** `ddtest`, one run through
  1024x768x32 and exclusive 640x480x8/16/32: 143 checks, 0 failures.
  On the 2D engine, compared with DirectDraw's emulation: colour fills,
  SRCCOPY copies (overlapping in four directions, clipped), source colour
  keys (surface key and override, 8/16/32 bpp), stretches (nine cases
  per depth incl. clipped and keyed), the primary as source and
  destination; no blit went to software (nv50hal logs those). Caps:
  BLT, BLTCOLORFILL, COLORKEY (SRCBLT), BLTSTRETCH (+ FX stretch/shrink),
  ROP SRCCOPY.

- 2026-11-02, **CRTC mirror byte writes clobber the dword's other three
  registers.** This replaces the explanation of the entry "need a read in
  between". DDEx1 at 640x480x8 showed noise after its first flip, even
  once it had flipped back to offset 0. `ddtest look8` diffed 0x619400..
  0x6194ff around the flips: our CR35 byte write (0x619435) left CR34 at
  0x38, then 0x07, while VBE 4F07 to the same start kept CR34 at 0. With
  4F07 the 8-bpp picture was right (photographed). At 32 bpp the junk in
  CR34 had shown nothing visible. nv50core.vxd now writes every CRTC
  register as its dword, read-modify-write; the 8-bpp flips then
  photographed right (front and back at 0x50000). The fake BAR0 in
  core/tests now puts junk into the other bytes of a byte write there, so
  test_scanout fails on the old code. `dispprobe enc8`: at 8 bpp 4F07 also
  keeps the start in 4-byte units with CR35 = bits 23:16 (y = 410 / 512 /
  819 / 1600 at pitch 640: CR35 1 / 1 / 1 / 3).
- 2026-11-02, **when the display takes a new start: at line counter =
  picture height.** `ddtest latch` writes the start straight through the
  VxD: a white buffer at line L1, black again at line L2, then 8 black
  frames, repeated for 6 s per case. The webcam recorded each case at 30
  fps with a 33 ms exposure; a white frame that reaches the screen shows
  as a bright video frame (mean luma 222 against 45-67). At 640x480 (counter
  0 = sync, total 525, picture 33..512 by the timing registers):
  white at 100 then black at 300 of the same frame was never seen, so the
  start is latched, not taken at once. White at 100, 350, 420, 450, 465
  or 475 with black at line 5 of the next frame was seen. White at 480,
  485, 495, 505 or 520 with black at 5 or 40 of the next frame was not
  seen. At 1024x768 (total 806, picture 33..800) white at 700..766 was
  seen and at 770, 776, 790 or 803 not. So the take point is the
  picture's height (480, 768), 33 lines before the blank. `ddtest band`
  places the picture on the counter: palette entry 0 white from line x1
  to x2 shows on screen rows ≈ x - 33..36 (photographed against marker
  rows), as the timing registers say. The display evidently fetches a
  frame from counter 0 on and shows it 33 lines later, taking the next
  start once the fetch is done, so a flip cannot tear. SCANOUT_STATUS
  reports this point as take_line (API 3).
- 2026-11-02, **guest clocks under load.** On an idle guest, QPC,
  timeGetTime and GetTickCount agree (3001 ms by QPC, 3002 ms by the
  others) and the line counter wraps 60 times per QPC second
  (`ddtest rate`). Under Donuts' load the guest's clocks run slow against
  the host: the HAL's 600-flip statistics lines arrived 10.04 s apart by
  the host's clock but measured 9.66 s inside the guest, so Donuts' own
  frame counter shows 62 at 60 Hz in this VM. With nv50hal's time
  fallback for flip completion set to exactly the take point, 2 % of
  Donuts' flips counted done early (61.2 flips a second by the host's
  clock at 59.96 Hz). The fallback now keeps a frame of margin and the
  line counter decides: 600 flips in 10.04 s by the host's clock, all seen
  taken on the counter.
- 2026-11-02, **Phase 3 H5: DX7 SDK DirectDraw samples on the card.**
  The binaries come from Microsoft's DirectX 7.0a SDK (archive.org item
  dx7adxf, dx7adxf.exe md5 e55086ddcef274fbfe47fc3199ae4386,
  DXF/samples/multimedia/ddraw/bin) and reach the guest on a CD image.
  Photographed:
  - DDEx1 and DDEx2 (8-bit flips, GDI text into the back buffer through
    GetDC, DDEx2's bitmap); DDEx3 (BltFast from offscreen surfaces);
    DDEx4 (colour-keyed sprites); DDEx5 (sprites plus palette animation).
  - Donuts (640x480x32: splash, game with ship, donuts, shots, score).
  - Stretch (windowed stretches at 1x1, 3x3, 3x1 through a clipper).
  - Wormhole (8-bit palette animation); FSWindow (16-bit flip chain with a
    GDI dialog over it).
  - DDOverlay says the adapter has no overlays; ModeTest lists 640x480 to
    1600x1200 at 8/16/32.

  Two driver bugs turned up on the way: the CR34 clobber above, and stale
  VxD handles. DirectDraw does not load nv50hal.dll into the application
  (no DLL_PROCESS_DETACH), and Win98 reuses process ids, so the next
  process with the same id used a closed handle (ERROR_INVALID_HANDLE from
  SCANOUT_BASE). The HAL now marks each process that opened a handle with a
  local atom. `ddtest` after the fixes: 171 checks, 0 failures.
- 2026-11-02, **Phase 3 H5: a DirectDraw game, Dink Smallwood 1.08** (RTsoft,
  freeware; dinksmallwood108.exe from dinknetwork.com, sha256
  d6be28b01602813df02439d4d2974bd38820dc9ce0ea71da5110fc825a360d8e,
  installed with its NSIS installer, started through its DFArc2 front
  end with True Color and Windowed off). Photographed:
  - the title screen (640x480x8 flip chain, palette, animated signpost);
  - the start of the game (Dink's house, fire animation, status bar,
    dialogue text), Dink walking with his mother moving around;
  - the in-game menu over the dimmed scene, and quitting back to the
    1024x768x32 desktop (mode restored, self-test ok).

  The HAL's statistics: 600 flips in 10.04 s (guest clock), every one seen
  taken on the line counter, nothing on COM1. Same session: Windows'
  idle monitor power-off reached nv50.drv as SwitchToBgnd (black screen,
  backlight on), and a key press brought the desktop back (SwitchToFgnd,
  mode set, self-test ok, repaint).
- 2026-11-02, **Phase 4 S0: the 3D engine runs programs from our compiler**
  (`build/shader-gpu smoke`, shader/tests/gpu). A vs_1_1 (`mov oPos, v0`,
  `mov oD0, v1`) and a ps_1_1 (`mov r0, v0`), compiled by our backend and
  linked by `sh_nv50_link`, draw a constant-red triangle in window pixels
  on a 64x64 pitch-linear target cleared to blue: 990 pixels inside red,
  2676 outside blue, 0 wrong, at BGRA8 and at RGBA32F (exact floats). This
  confirms on the card what Mesa's sources only implied:
  - a vertex is emitted when immediate-mode attribute 0 is written last
    (VTX_ATTR_4F, every attribute CONST and unfetched);
  - code written by the CPU through BAR1 runs after a BAR flush and
    CODE_CB_FLUSH;
  - a linear render target works (RT_HORIZ LAYOUT_PITCH | pitch);
  - window coordinates work with VIEWPORT_TRANSFORM_EN 0;
  - the push buffer's ROP fence (QUERY_GET CROP) makes the target
    readable through BAR1.
- 2026-11-02, **Phase 4 S1 and S2: 113 shader fixture programs run on the
  card, all identical to the simulator** (`build/shader-gpu fixtures`,
  shader/tests/gpu/fixtures_gpu.c, the fixture harness with a GPU hook).
  - Pixel programs (S1): a vertex program built as IR feeds every input
    of the program under test from a vertex constant. All 75 fixtures
    without textures or depth output match the interpreter, and every
    covered pixel of the 8x8 target is identical.
  - Vertex programs (S2): one point; the result map takes the position
    from the constant entries (0x41 0x41 0x40 0x41), and routes the
    program's o[] words, 4 per draw, into a pass-through pixel program.
    All 38 fixtures match, among them relative addressing through a0,
    lit/expp/logp, skinning, uninitialised temps, fog and point size.
  - Bit for bit, all 113 card results equal envytools' FP/SFU models in
    our ISA simulator (HAL mode, w = 1). So the simulator's arithmetic
    and its decode of these programs hold on silicon.
  - Not yet run: 42 texture fixtures (S3) and 5 that write depth (need a
    zeta buffer). Our backend has one colour output only ("more than one
    colour output" for MRT).
- 2026-11-03, **Phase 4 S3: textures on the card. 153 of 160 shader fixture
  programs run, all equal to the interpreter and to the simulator bit for
  bit** (`build/shader-gpu fixtures`).
  - Textures are RGBA32F (the fixtures' float texels, some negative)
    with TIC/TSC entries generated from rnndb g80_texture.xml: 2D
    pitch-linear (TWO_D_NO_MIPMAP), cube maps block-linear (one 64 B x
    4-row GOB per face).
  - Block-linear on PTE kind 0 traps: TRAP_TEXTURE TP0 00000009
    LINEAR_MISMATCH at the next fence, and the draw reads 0. The texture
    unit checks the layout against the page's kind.
  - With Mesa's kind for 128-bit colour, 0x74 (type 0x01, no bank swizzle;
    the core now accepts such kinds), all four cube cases are right: face
    selection through texm3x3tex, texm3x3spec / vspec reflection, BumpEarth.
  - A sampler the program uses without a fixture texture gets the
    interpreter's missing texture, (0, 0, 0, 1). A left-over binding from the
    case before had broken one fixture.
  - All of ps 1.x tex/texcoord/texkill/texbem/texreg2*/texm3x2*/texm3x3*,
    ps 1.4 texld/texcrd/bem and the point/linear/wrap/clamp cases match;
    linear filtering at the fixture's sample point too.
  - Left: the 7 programs that write depth (a zeta buffer).
- 2026-11-03, **Phase 4: all 160 shader fixture programs run on the card,
  all equal to the interpreter and to the simulator bit for bit**
  (`build/shader-gpu fixtures`). The 7 programs that write depth draw with
  a block-linear colour target (kind 0x74, RT_HORIZ = width, tile mode 0)
  and a Z32_FLOAT zeta buffer (kind 0x40, type 0x01; depth test ALWAYS
  with writes). The depth read back at every pixel equals the
  interpreter's oDepth. Block-linear addressing for the read-back (64 B x
  4-row GOBs, row-major, linear inside the GOB) holds on the card, also for
  the colour targets.
- 2026-11-03, **G92 texture filtering, measured** (`build/shader-gpu
  filter`; RGBA32F textures, linear filtering, ps_1_1 `tex`).
  - **Axis weights.** The weight is frac(u * width - 0.5) rounded half up
    to a multiple of 1/256: texels 0 and 1 sampled at the 1025 fractions
    k/1024 give 257 distinct weights (0.5/256 -> 1/256, 253.5/256 ->
    254/256). At 997 non-dyadic coordinates u = j/997 this rule matches all
    997. Rounding u * width first misses 2, rounding u to 2^-16 first misses
    8, truncating misses 498.
  - **Bilinear weights.** A 2x2 texture with one-hot texels returns the
    four weights directly. With A and B the rounded axis weights (units of
    1/256), w11 = A * B / 256 rounded half up, w10 = A - w11,
    w01 = B - w11, w00 = 256 - A - B + w11, so they always sum to 256: all
    399 samples match. Rounding each product separately misses 7.
  - **Texel values.** At exact weights the result equals
    t0 * (1 - f) + t1 * f in float, bit for bit, for arbitrary FP32 texels.
  - The interpreter keeps exact weights (the D3D reference). The sampler
    has the card's rule as `sh_texture.weight_bits = 8`, and the simulator
    as the mode `tex_weight_bits`, which the card runner turns on.
- 2026-11-03, **Phase 4 S4 (started): the fixed-function suite on the
  card** (`build/shader-gpu ff`: test_ff's Windows-recorded results,
  reference comparisons and 200 random states, every vertex and pixel
  program on the 3D engine).
  - 3394 program runs: 3054 match the interpreter, and 251 differ as the
    simulator with the measured filter weights predicts. 3106 equal the
    simulator bit for bit.
  - 81 skipped: volume textures, which the runner does not build yet.
  - 8 fail, all pixel programs that sample filtered textures:
    - Some programs sample 4x4 cube maps with linear filtering. The card
      differs from the interpreter and the simulator by up to 0.13,
      stably; cube-face orientation (an open assumption in sampler.c)
      is the first suspect.
    - Others differ from run to run: the same draw gives 0.857, 1, 0.912
      and 1, and the whole suite reproduces that sequence. Ruled out:
      reuse of texture buffers, code at a reused offset, BAR writes
      landing late (now read back) and a missing GRAPH_SERIALIZE before
      TEX_CACHE_CTL.
    - Under investigation.
- 2026-11-03, **texture results arrive asynchronously; the backend reused
  their registers** (found by the fixed-function suite on the card).
  - The program: `texauto all` writes four registers, but the program
    read only three, so the register allocator gave the fourth ($r8) to
    an ALU result. The fetch's late write then overwrote it now and then.
  - The same draw read 0.857, 1, 0.912 and 1 in four runs. Every
    simulator and interpreter run gave 0.953.
  - Ruled out first: texture buffer reuse, code at a reused offset, BAR
    write ordering, a missing GRAPH_SERIALIZE before TEX_CACHE_CTL, and
    two filtered textures as such (a minimal two-texture program was
    stable over 12 runs).
  - Fix (backend): a fetch writes only the components read after it,
    packed from the group base as the texture mask packs them (envydis:
    enabled components take consecutive registers), so a register a
    fetch writes is never reused before something reads it. The mask was
    always .xyzw before (opt.c tex_masks, emit.c).
  - The simulator now reports an ALU write to a register a fetch writes
    and nothing has read. `make test` caught that hazard in existing
    programs (BEM, the Windows bump cases) until the fix.
  - After the fix, the fixed-function suite has 2 failures left, both
    cube maps (below), and no draw with differing pixels.
- 2026-11-03, **cube maps on the G92, measured** (`build/shader-gpu cube`;
  4x4 RGBA32F faces whose texels encode face, x and y, point sampled).
  - All 96 texel centres on the 6 faces land where the OpenGL face table
    (sampler.c, an assumption until now) says.
  - Ties between axes of equal magnitude go z before y before x:
    (1,1,1) -> +Z, (1,1,0) -> +Y, (0,1,1) -> +Z, (1,0,1) -> +Z. The
    interpreter had x before y before z; D3D leaves ties open, so the
    interpreter now follows the card.
  - A zero direction reaches the card as (0,0,0) (the backend's
    normalisation, 0 * rcp(0) = 0 under MUL_ZERO_WINS) and samples the +Z
    face's centre. The interpreter returned (0,0,0,1); it now gives the
    same as the card.
  - The fixed-function cube cases also need CLAMP addressing on the
    faces: D3D9 cube maps filter within a face, so the HAL must set
    CLAMP_TO_EDGE for cube textures whatever the address state says.
    With WRAP, linear filtering pulled in the face's opposite edge (off
    by up to 0.13).
- 2026-11-03, **Phase 4: the fixed-function suite passes on the card**
  (`build/shader-gpu ff`: 8110 checks, 0 failures; test_ff's
  Windows-recorded results, reference comparisons and 200 random states).
  - 3394 program runs: 3058 match the interpreter, and 255 differ as the
    simulator with the card's filter weights predicts. 3114 equal the
    simulator bit for bit; no draw has differing pixels.
  - 81 runs with volume textures are skipped (the runner has no 3D
    textures yet).
  - All 160 fixture programs still match bit for bit.
- 2026-11-03, **volume textures on the G92: layout and trilinear weights,
  measured** (`build/shader-gpu tri`).
  - Layout: RGBA32F volumes up to 4x4x4 are block-linear with 4 GOBs per
    block in depth (TIC GOBS_PER_BLOCK_DEPTH_FOUR, PTE kind 0x74, as Mesa
    picks for small volumes): slice z at byte z * 256 inside the block.
  - Weights: 299 lookups of a 2x2x2 volume with one-hot texels give the
    eight corner weights directly. They are all, exactly: per slice z the
    total T = C or 256 - C, then (each product rounded half up)
    X1 = A * T / 256, X0 = T - X1, w11 = X1 * B / 256, w10 = X1 - w11,
    w00 = X0 * (256 - B) / 256, w01 = X0 - w00. A, B and C are the rounded
    axis weights.
  - Separable products (0 of 299), the 2D rule per slice (127), and the
    2D rule on x and z followed by a y split (291) do not fit. The 8
    misses of the last were all exact ties, and they showed the x totals
    of the two slices are rounded independently (they can sum to A + 1).
  - For T = 256 the rule is identical to the measured bilinear rule for
    all 65536 (A, B).
  - 400 random lookups of a random 4x4x4 volume with wrap match the
    sampler model within 1.2e-7.
- 2026-11-03, **Phase 4 S4: the fixed-function suite passes on the card
  with nothing skipped** (`build/shader-gpu ff`: 8110 checks, 0
  failures).
  - 3394 program runs: 3115 match the interpreter, and 279 differ as the
    simulator with the card's filter weights predicts. 3186 equal the
    simulator bit for bit.
  - All 160 fixture programs still match bit for bit.
- 2026-11-03, **the ISA simulator's four model assumptions, measured on
  the card** (`build/shader-gpu assume`; small programs, some patched
  where the backend never emits what is tested).
  - **exit** (assumption wrong, now fixed in sim.c): an exit flag ends
    the program even when the instruction's predicate is false, also
    for `exit (never) nop` (f0000001 e0000001). Only the instruction's
    write is skipped.
    - With `exit (never) nop` in front of out = c1, the output was
      leftover register contents, in 3 of 3 runs.
    - In a cmp program, an exit on each of the 8 predicated movs ended
      the program there in all 8, 4 of them with a false predicate.
    - Pitfall: registers keep what earlier programs (even earlier
      processes) left in them. A first run seemed to show "no exit",
      because the leftovers equalled the expected constant.
    - The backend never puts exit on a predicated instruction (it
      appends an exit nop), so no emitted code changes.
  - **cbound** (confirmed): `ld c[]` at or beyond the bound size reads 0.
    Memory there held 777.0 (read back through BAR1), yet the card read
    0. Tested at words 64, 65, 1020, 4092 and 16380 with a 256 B bound.
  - **cube** (confirmed): `texauto cube` needs the major axis at +-1.
    - The face is still chosen by the major axis, but the other two
      coordinates map as (sc + 1) / 2 without division.
    - At major axis 2, 54 of 96 texel centres were right; at 0.5 and
      at 1/32, 24 of 96. The control at 1 got 96 of 96.
  - **MUL_ZERO_WINS** (confirmed, 16 of 16 runs bit for bit with the
    simulator): mul and mad give +0 for 0 * +-inf, -0 * inf and 0 * NaN,
    in vertex and pixel programs. With ISA_FLAGS 0 they give NaN
    0x7fffffff.
- 2026-11-03, **texture coordinates on the G92: where WRAP applies, and
  NaN** (`build/shader-gpu assume texwrap` / `texinf`; found by
  test_nv50's random programs 1651 and 2473, which divided by a zero
  input and sampled at inf).
  - WRAP applies to the normalised coordinate before it is scaled to
    texels: u - floor(u). Over 600 coordinates with integer parts up to
    2^20, this matched all 600 exactly; scaling first matched 585.
  - A NaN coordinate becomes 0. Under WRAP, +-inf and huge values
    therefore sample as u = 0 (inf - floor(inf) is NaN).
  - Under CLAMP, +inf / -inf take the last / first texel like any huge
    value, and NaN takes the first.
  - Pitfall: an infinite *input* reaches a pixel program as NaN,
    because interpolating a constant inf gives NaN. The probe reads its
    coordinate from c0 for that reason.
  - D3D leaves all of this open. The sampler (`sampler.c coord()`)
    now follows the card in the interpreter too.
  - The mask packing envydis describes holds for all 15 texauto masks:
    enabled components land in consecutive registers from the first
    (`assume texmask`).
- 2026-11-03, **a read waits for a texture fetch only if it reads the
  fetch's first destination register** (test_nv50 random program 2217
  on the card).
  - Symptom: `texauto` into $r7..$r10, then `min $r2 $r9 $r10` read .w
    as the value $r10 held before the fetch: -8, which the same
    program writes to $r10 near its end, left by earlier threads.
  - Discard then fired on some runs and not on others, depending on
    what the registers held.
  - Inserting `mov b32 # $r7` (bit bucket destination) after the fetch
    fixes it; `mov # $r8`, `$r9`, `$r10` or 4 nops do not.
  - Once the first register is read, all results are there.
  - A short hand-written program (`assume texraw`) always saw its
    results in time. The race needs a longer program.
  - Fix (emit.c `tex_wait`): before the first instruction that reads or
    writes a register of a fetch not yet waited for, without reading its
    first register, the backend emits `mov b32 # $rfirst`. That adds 2
    instructions over the 240 programs of `make shader-hw-check`.
  - The simulator reports such a stale read as an error. Without the
    fix, it flags 30 of test_nv50's 3000 random programs; the card had
    exposed 1.
- 2026-11-03, **Phase 4 S4: test_nv50's programs pass on the card**
  (`build/shader-gpu nv50`: the 27 direct-IR op programs and the 3000
  random IR programs, vertex and pixel).
  - 3027 runs: 2839 match the interpreter, and 188 differ as the
    simulator with the card's rules predicts. 2914 equal the simulator
    bit for bit.
  - The same holds with every register poisoned (8, then -0.5) before
    each pixel program (`NV50_GPU_POISON`).
  - Fixtures 160 of 160, fixed-function suite 8110 checks: all still
    pass. `make hw-test` now runs ff and nv50 as well.
- 2026-11-03, **linked programs on the card** (Phase 4 S4).
  - **Linkage pair** (`build/shader-gpu nv50 link`): test_nv50's vs_1_1
    -> ps_1_4 pair, linked by sh_nv50_link, in 24 draws: the VP
    computes the position with w = 1, 2 and 0.5, and the pixel program
    reads oT1.xyw through t1_dw.
    - All 24 match the interpreter's vs -> ps chain, and every covered
      pixel is equal.
    - This covers perspective interpolation with w != 1, which the
      per-stage runner (w = 1) does not.
  - **Fixed-function chains**: `build/shader-gpu ff` now also draws each
    of test_ff_nv50's linked VP -> FP chains as one point.
    - The result map takes HPOS from its constant entries; the other
      outputs go to the interpolants as linked.
    - 1103 chains: 849 match the per-stage chain, and 254 match the
      simulator's run of the same linked chain in the card's mode
      (filtered textures). None fail.
  - `make hw-test` (info, vram-test, smoke, fixtures, ff, nv50) passes
    in 22 s.
- 2026-11-03, **no linear colour target with a depth buffer** (Phase 5
  design input; gpu3d with the colour target left pitch-linear while
  ZETA_ENABLE = 1, `build/shader-gpu fixtures`, the 7 depth programs).
  - Every draw raised PGRAPH DATA_ERROR 0x12, which nouveau names
    RT_LINEAR_WITH_ZETA (methods 0x500 / 0x508). Mesa never pairs the
    two either (state_validate.c).
  - Consequence for Direct3D: a render target used with a Z buffer must
    be block-linear. The VBE window scans out linear memory, so
    presenting such a back buffer needs a 2D-engine copy (block-linear
    to pitch) rather than a CRTC flip alone.
- 2026-11-03, **Phase 5 D0: the Direct3D HAL device appears** (Win98 SE
  VM, DirectX 9.0c runtime, nv50hal.dll with `hal32/d3d/`).
  - The device is DX7-level: no hardware T&L and no GetDriverInfo2, and
    it draws nothing yet.
  - The DX7 SDK samples Boids (windowed) and Billboard (windowed, then
    full screen at 640x480x16 through Alt+Enter) create HAL contexts
    (interface 3).
  - They register their targets, Z buffers, textures and the runtime's
    system-memory vertex buffers through CreateSurfaceEx.
  - They send DrawPrimitives2 streams that the HAL's walker sizes token
    by token with no unknowns: 188,735 calls and 10.8 million draw
    tokens from Boids.
  - Full screen: a two-buffer flip chain in the VBE window, the back
    buffer as render target, flips through Flip, and a SETRENDERTARGET
    every frame.
  - Call sequence: `docs/ddi/d3d-handshake.md`.
- 2026-11-03, **Phase 5 D1: Direct3D clears on the card**
  (`tools/win98/d3dtest`, 16 checks, 0 failures).
  - The setup: a DX7 HAL device on a 70x45 offscreen render target with
    a Z buffer attached, in the desktop's 32-bit format and in R5G6B5.
  - Clear (colour and Z) of the whole target and of a rectangle runs on
    the 3D engine. The draw goes into a block-linear shadow, which the
    2D engine copies into the linear surface for Lock; every pixel came
    back right.
  - A Blt of the target shows the same pixels.
  - Rows written by the CPU through Lock survive a later Clear of
    another rectangle (the shadow takes the linear content first).
  - The 2D engine's block-linear <-> pitch copies were checked first
    from Linux (`build/shader-gpu rtcopy`, BGRA8 and B5G6R5, 70x45):
    0 pixels differ in either direction.
  - The clear colour's float-to-unorm conversion rounds exact ties
    downward: 0.5 gives 0x7f in 8 bits and 31.5 gives 31 in 6 bits.
    Irrelevant for D3D's 8-bit clear colours, which convert without ties.
  - Billboard full screen: each buffer of the flip chain gets its own
    shadow, and flips go on. Billboard draws its picture with triangles,
    so the screen shows nothing of it before D2.
- 2026-11-03, **Phase 5 D2: pre-transformed draws on the card**
  (`tools/win98/d3dtest`: 16 D1 checks and 13 D2 checks, 0 failures).
  - The D2 scenes run on the HAL device and on DX7's RGB software
    device and are compared pixel for pixel. Coverage matches exactly
    and colours within 1-4 levels: both windings with each cull mode,
    Gouraud and flat shading, the depth test, alpha blending, the alpha
    test (alphas just below, at and above the reference, four
    functions), strips, fans, an indexed list, points, specular add.
  - The fill rule is checked exactly against a CPU rasterizer with
    D3D's top-left rule: 0 of 3150 pixels differ.
  - The RGB device is not exact on edges through pixel centres: it
    drew pixels on right edges and left out pixels on left edges, where
    the HAL follows the rule. The comparison scenes therefore keep
    their vertices off the pixel grid.
  - Lines differ in 11 pixels (D3D's last pixel and row choice); this
    is reported as a known gap.
  - The DX7 reference rasterizer is not installed: the SDK has only its
    symbols, so enablerefrast.reg finds nothing.
  - Boids (DX7 SDK) runs full screen at 640x480x16, flip-paced at 59.76
    fps, with the runtime's software T&L; textures are missing until D3.
- 2026-11-03, **Phase 5 D3: textures on the card; D2 stencil**
  (`tools/win98/d3dtest`: 16 D1, 14 D2 and 14 D3 checks, 0 failures).
  - Block-linear mip chains copied from DirectDraw's linear levels by the
    2D engine, in Mesa's miptree layout (per-level tile mode from the
    height), sample correctly: point sampling in A8R8G8B8, X8R8G8B8,
    R5G6B5, A1R5G5B5 and A4R4G4B4 matches the RGB device exactly (16-bit
    formats within 7 levels: the RGB device expands 5/6-bit channels by
    shifting, the G92 by bit replication).
  - Address modes WRAP/MIRROR/CLAMP/BORDER match the RGB device exactly.
    Texture alpha with blending is within 2 levels, and a texture
    written between two draws is picked up.
  - Checked against exact CPU values instead of the RGB device, which
    is not exact there:
    - bilinear filtering: within 1 level (the RGB device's weights are
      coarse, 5 levels off);
    - mip level selection by size (LOD 0..4): exact;
    - LOD bias and MAXMIPLEVEL: exact (the RGB device ignores the LOD
      bias);
    - a linear mip filter at LOD 0.5: within 1 level;
    - two texture stages: within 1 level (the RGB device does only one).
  - Stencil (REPLACE, INCRSAT, z-fail, read and write masks, DECR
    wrapping) matches the RGB device with a D24S8 buffer (Z32F_S8 here).
  - DX7 SDK Boids (textured globe), Billboard (alpha-tested trees,
    clouds, shadows) and MTexture (single-pass multitexture) run full
    screen at 59.76 fps with the runtime's software T&L.
- 2026-11-03, **Phase 5 D3: DXT1-5 and TEXBLT; the G92's DXT1 decoding**
  (`tools/win98/d3dtest`: 20 D3 checks, 0 failures overall).
  - DXT1-5 textures sample correctly from block-linear copies made by
    the 2D engine treating each block as 2 (DXT1) or 4 (DXT3/5) BGRA8
    pixels, in Mesa's layout from the rows of blocks. A 32 x 32 DXT1
    chain down to 2 x 2 is exact; its levels under 32 texels go through
    a CPU realignment, because their rows are not 64-byte aligned.
  - DXT3 explicit alpha is exact. DXT5 interpolated alpha is within 2 of
    ((8 - i) a0 + (i - 1) a1) / 7.
  - **DXT1 colour decoding is NVIDIA's, not the format description's.**
    Point-sampled texels of four blocks (two four-colour, two
    three-colour) read back through the HAL:
    - red and blue are interpolated from the 5-bit values:
      (2a + b) * 22 / 8 with four colours, (a + b) * 33 / 8 with three;
    - green is interpolated from the 8-bit expansions g0, g1 with
      d = g1 - g0: (256 g0 + d/4 + 128 + 80 d) / 256 for colour 2 and
      (256 g1 - d/4 + 128 - 80 d) / 256 for colour 3 (128 d for the
      three-colour mid point), C integer division throughout;
    - all 16 interpolated texels match this exactly. It is the decoder
      rgbcx calls cBC1NVidia. White/black blocks give green 0xaf/0x50
      where thirds give 0xaa/0x55.
    - d3dtest checks DXT1 against this model with tolerance 0.
  - TEXBLT (IDirect3DDevice7::Load) of a rectangle from a system-memory
    texture matches the RGB device exactly, and a Load of a 6-level
    chain fills every level. DX7 refuses a NULL source rectangle for
    Load (E_INVALIDARG).
- 2026-11-03, **Phase 5 D4: transform and lighting on the card**
  (`tools/win98/d3dtest`: 24 D4 checks, 0 failures overall).
  - Untransformed vertices on the T&L HAL device go through the
    fixed-function vertex programs. They are compared with the HAL
    device where the DX7 runtime transforms and lights in software (same
    rasterizer, perspective camera), and with the RGB device
    (orthographic camera).
  - The T&L results:
    - coverage is exact in every scene: transforms with perspective and
      the depth test, clipping at the near plane and the viewport edges,
      the viewport's depth range against pre-transformed geometry;
    - two directional lights, a point light with range and attenuation, a
      spot light, specular with and without a local viewer, and material
      sources are within 2 levels of the runtime's software lighting;
    - vertex fog is within 1;
    - texture coordinates, a texture matrix, camera-space-normal texgen
      and both together are exact.
  - The RGB device interpolates colours linearly on the screen where the
    G92 interpolates them perspective-correctly: up to 9 levels across
    large perspective triangles. The RGB device also does not texture
    untransformed vertices (it shows the vertex colour, or nothing with
    texgen).
- 2026-11-03, **Phase 5 D3: bump mapping and cube maps** (d3dtest, 0
  failures).
  - BUMPENVMAP with a V8U8 map, and BUMPENVMAPLUMINANCE with an X8L8V8U8
    map, move the next stage's coordinates and scale its colour exactly
    as computed: G8R8 and A8B8G8R8 TIC formats with SNORM du/dv and UNORM
    luminance.
  - **L6V5U5 (TIC B6G5R5) reads du and dv unsigned** whatever the TIC
    types say. A map of du = +8, dv = -8 (5-bit two's complement 24),
    L = 32 shifted u by 0 texels and v by +1 where +1 and -1 were
    expected. That is what 8/31 and 24/31 times the matrix (15/64) give;
    the luminance (32/63) was right. L6V5U5 is not offered.
  - A 4 x 4 cube map in Mesa's layout, sampled through 3D texture
    coordinates over every texel of all six faces, matches D3D's face
    selection and (sc, tc) formulas exactly; faces in D3D's order are the
    hardware's layers.
- 2026-11-03, **Phase 5 D3/D5: managed textures; DX7 SDK survey, first
  batch** (d3dtest 0 failures; ddtest 171 checks, 0 failures).
  - A managed (DDSCAPS2_TEXTUREMANAGE) V8U8 bump map made DrawPrimitive
    fail with E_NOTIMPL: the runtime fills the video-memory copy with a
    DirectDraw Blt from system memory, which DirectDraw's emulation does
    not do for bump formats. With DDCAPS_CANBLTSYSMEM and the HAL
    copying same-format system-memory blits onto its textures, the
    managed bump map and a managed R5G6B5 texture draw exactly.
  - The runtime announced the BumpWaves bump map's handle again with
    CreateSurfaceEx every frame while it could not load it (278 times in
    one run).
  - DX7 SDK samples, full screen 640x480x16 on the T&L HAL device,
    photographed:
    - right: Bend, Boids, Billboard, MTexture, Compress (DXT1), Dolphin,
      Filter, Fireworks, Flare;
    - wrong: BumpEarth (the managed bump map; fixed above, to be
      re-run), BumpWaves (white water, same cause), EnvCube (almost all
      white), ClipMirror (the reflection is not clipped: no user clip
      planes yet).
- 2026-11-03, **Phase 5 D4: user clip planes on the card**
  (d3dtest 0 failures).
  - The fixed-function vertex programs write one clip-distance output
    per enabled plane, dp4 of the view-space position and the plane; the
    linkage puts them right after the position in the result map, with
    SEMANTIC_CLIP = (count << 8) | 4 and CLIP_DISTANCE_ENABLE.
  - Two planes on a sphere match the runtime's software clipping
    exactly in coverage, against the HAL device and against the RGB
    device.
  - ClipMirror now clips its reflection to the mirror (photographed).
  - The shader tests (`make test`) check the clip distances of random
    fixed-function scenes in the interpreter and the NV50 simulator.
- 2026-11-08 (night), **the display policy on the card (API 9;
  docs/display-policy.md; `nv50tool disp-probe --save`, `disp-ports`,
  `native-set --primary/--secondary/--refresh/--identify`, `disp-set
  --out2/--mode2/--flip-test`; the capture card on port 1, the owner's
  EIZO EV2436W through the DVI-I-to-VGA adapter on port 2; VM off, card
  on vfio-pci; logs and captures in the session scratchpad, summarised
  here)**:
  - **The EV2436W's EDID** (read with `disp-probe --save`, committed as
    ref/dumps/2026-11-08-ev2436w-edid.bin; the MS2130's, never committed
    before, as ref/dumps/2026-11-08-ms2130-edid.bin): EDID 1.3, input
    analog (byte 20 = 0x68), feature byte 0xea (no default GTF), range
    limits 55-76 Hz / 31-81 kHz with a maximum pixel clock byte of 0xc8
    (2000 MHz: meaningless; the card's 400 MHz DAC limit applies),
    established 640x480@60/72/75, 800x600@56/60/72/75, 1024x768@60/70/75,
    1280x1024@75, standard 1600x1200, 1280x1024, 1280x960, 1680x1050,
    1280x720 at 60, preferred DTD = DMT 1920x1200@60 (193.25 MHz) exactly.
    The MS2130 lists two 2560x1440 DTDs (241.7, 256.25 MHz) in its CEA
    block and standard timings "01 00" (unused, not "01 01").
  - **Ports**: DCB connector 0 = port 1 (dcb 0 ANALOG DAC1, dcb 1 TMDS
    SOR0, I2C 0), connector 1 = port 2 (dcb 2 ANALOG DAC2, dcb 3 TMDS
    SOR1, I2C 1), every entry for both heads. The probe found port 1
    digital "HJW HD TO USB" (DAC1 load: none), port 2 analog "ENC
    EV2436W" (DAC2 load: seen).
  - **The primary's limits**: with the EIZO primary the mode list offers
    640x480 60/72/75, 800x600 56/60/72/75, 1024x768 60/70/75, 1280x1024
    60/75, 1600x1200, 1920x1080 and 1920x1200 at 60 (DMT only: GTF
    would have added 640x480@65/70 and others, which the EIZO does not
    declare); 1024x768 at 85 asked -> 75 set (head 0 1312x800 78.75 MHz,
    DAC2 polarity ++), 1280x1024 "optimal" -> 75 (1688x1066, 135 MHz), 3
    supervisor stages, 0 errors each. With the capture card primary every
    size is offered at 60 only and set at its 1080p, the picture centred
    by default (capture: 1024x768 1:1 at columns 448-1471).
  - **Clone on two heads** (`disp-set --out 1 --out2 2 --src 1024x768`):
    head 0 SOR0 at 1080p60, head 1 DAC2 at the EIZO's 1920x1200
    (2592x1245, 193.25 MHz, sync -+, picture 1600x1200 aspect), one
    UPDATE, 3 stages (SUPERVISOR 0x7e0/0x7f0: both heads), dcb 2's OnInt2
    script for head 1, 0 errors; the capture card shows head 0 unchanged.
    Compared with nouveau driving DAC2 from head 1
    (ref/dumps/2026-11-08-nouveau-dac-clone.txt): VPLL1 0x614900-908,
    0x614a00, 0x615280, the DAC2 block 0x61b000-0c, 0x610b68/6c and head
    1's raster/clock mirror (0x611010-0x611040) identical; differences in
    head 1's surface, viewport and cursor words (another source size; our
    cursor on), in 0x611000/04 (00401004 ours, 0 nouveau's), 0x611154/
    60/6c (0 ours, 1 nouveau's) and 0x6111c8/cc, and 0x61b010 (30000601 ours, 00000601 nouveau's; bits 28-29,
    unexplained) and 0x61b064 (a counter). Both cursor channels come up
    as nouveau's chid 7 + head says: 0x610270 and 0x610280 read 00010005,
    the user pages at BAR0 0x647000 and 0x648000, FREE 4.
  - Through the API: primary port 2 (EIZO, 1024x768@75 on head 0, DAC2)
    with the capture card as secondary on head 1 (SOR0 SOR_SET_CONTROL
    0x102, 1080p, aspect): capture shows the 1440x1080 pillarbox; 8 bpp
    with the LUT on both heads (full scaling, the grey ramp right on
    capture). Release (fini): head 1 is turned off first (OffInt1/OffInt2
    scripts of dcb 1 on head 1, SOR0 detached), then the cursors and the
    engine, 0 errors.
  - **One UPDATE with both heads' HEAD_SET_OFFSET completes after the
    later of the two heads' vertical blanks** (`--flip-test`, notifier
    UPDATEs): head 1 at 75 Hz (1312x800) against head 0 at 60: pushed at
    lines 944/241, done 9.3 ms later at head 1's blank start (798) with
    head 0 long past its own (1121); pushed at 803/715, done at head 0's
    1119 with head 1 past its blank. Head 0 alone: done at its line
    1119-1121 (the take_line the HAL uses). Whether head 0 latches at its
    own blank while the UPDATE waits for head 1 is not visible in any
    register found: the OFFSET method mirrors (0x610a84/88 + h * 0x540)
    change 30 us after the push, before any blank. To check in the VM:
    flip pacing with the second screen on.
  - **The display engine wedges from the state a FULL release leaves on
    Linux**: the first `native-set` of the day found 0x6194e8 = 0x803,
    INTR_1 bit 8, the core channel active (0x0d07001b) and head 0 at
    800x525; the handover ran, our core channel came up busy
    (0x8d0f001b) and the mode set's UPDATE never raised a supervisor
    (timeout, released FULL, which set 0x6194e8 bit 0 again and the
    hardware raised INTR_1 bit 8 again: the same state). One `nv50tool
    disp-init` (handover with the channel already inactive, 0x49070008)
    left the engine idle (0x610200 49000008, 0x6194e8 0) and every set
    after it worked. A Linux-side hazard only (in the VM the VBIOS answers
    the handover); recover with `disp-init`, not `post --force`.
  - **The primary swapped in one session** (`native-set --primary 1
    --secondary on --then-primary 2`): one UPDATE moves DAC2 from head 1
    to head 0 and SOR0 from head 0 to head 1 (nouveau commits the detach
    first, flush_disable, then the attach): 3 stages, DAC2 owner 1 and
    SOR0 owner 2 armed, 0 errors, the capture card shows the 1440x1080
    picture through head 1 (columns 240-1679).
  - Centred with a desktop larger than the screen (1920x1200 on the
    capture card's 1080p) took nouveau's CENTER path, each side clamped
    on its own: 1920x1080, squashed. Now the proportions are kept in that
    case: the capture shows the picture at columns 96-1823 (1728x1080).
  - **DISP_IDENTIFY**: each head shows its port's number (the capture
    card "1" whether it is head 0 or head 1). White on dark blue
    (0x000060) made the MS2130 deliver the whole frame in false colours
    (border 0x010101 as 80/00/80, the digit as 80/ff/80, the blue as
    78/00/c2) for as long as it was shown; white on 0x303030 is right
    (2c2c2c/ffffff on capture). A capture-card artifact; a flat grey
    frame is right too.
- 2026-11-13 (late night), **table fog (FOGTABLE, ZFOG, WFOG) checked
  pixel by pixel in the VM** (d3dtest TF; logs in
  ~/nvlegacy-traces/2026-11-13-tablefog/). LINEAR/EXP/EXP2 bands
  against the SDK formulas, within 1 of 255 on 32 bpp, on the DX7 HAL
  and T&L HAL and through IDirect3DDevice3/2: XYZRHW z fog (rhw 1 with a
  z gradient; z constant under rhw 1 .. 0.2 and rhw 0, Wine ddraw7
  `test_table_fog_zw`), untransformed through an orthographic
  projection (z_clip). Two driver defects found and fixed
  (hal32/d3d/draw.c, dp2.c):
  - XYZRHW vertices always took z: vs_constants hard-coded the depth
    select instead of following the projection, so a perspective
    projection with pre-transformed vertices, and every untransformed
    draw on the plain HAL device (the runtime transforms and sends
    XYZRHW), got z fog where Windows gives w = 1/rhw. The DX7 runtime
    sends a HAL device no SETTRANSFORM, only D3DDP2OP_WINFO: measured
    w 1 .. 1 for identity and orthographic projections, 1 .. 19.999 for
    the near-1/far-20 perspective one (the T&L HAL gets both). The
    select now takes w when the projection is not affine or WINFO's
    ends differ.
  - LINEAR with FOGSTART == FOGEND fogged everything; Windows' table
    fog is a step at end (Wine ddraw7 `test_fog_special`); now a scale
    of 1e30 instead of 0. Vertex fog keeps "everything fogged".
  Afterwards d3dtest (267 checks), `d3dtest legacy` and d3d8test: 0
  failures. Not checked: a z gradient under varying rhw (whether
  NVIDIA's Windows driver interpolates the fog z linearly on the screen
  or perspective-correctly, as this driver does, is not known; FF.md
  section 7), and the w case through IDirect3DDevice2 (W fog came with
  DX6).
- 2026-11-13 (night), **ZBIAS as a polygon offset, D3DRS_MULTISAMPLEMASK
  through MSAA_MASK** (hal32/d3d/draw.c emit_rs; caps: RASTERCAPS_ZBIAS).
  Measured in the VM (logs in ~/nvlegacy-traces/2026-11-13-zbias-mask/):
  - `POLYGON_OFFSET_UNITS` on a Z32_FLOAT buffer is in GL's units
    (2^-24 for depths in [0.5, 1)): Mesa's nv50 `offset_units * 2.0f`
    gave twice the offset (d3d8test's sweeps: ZBIAS 1 on D16 moved by 2
    D16 steps at 0.5 and 0.9, ZBIAS 16 on D24S8 by 32 2^-24 steps). With
    the units as GL's, ZBIAS n is n steps of the application's Z format
    (2^-16 for a 16-bit buffer, the units scaled by 256; 2^-24 for 32
    bits): the boundary at exactly 8 of 8 eighths in all four sweeps
    (LESS fails at equality). FACTOR -n (Wine's legacy depth bias): a
    decal with its own vertices on a plane tilted from 0.3 to 0.9 shows
    whole with ZBIAS 1. d3d8test, d3dtest (DX7 on 16- and 32-bit Z) and
    `d3dtest legacy` (IDirect3DDevice3 and 2): 0 failures.
  - `MSAA_MASK(0..3)`, the same 16-bit mask in all four words (Mesa's
    nv50_validate_sample_mask): bit n writes sample n; masks 0, 1, 3,
    7, ... add one sample each and every single bit is one sample, at
    2x, 4x and 8x (8x's two-pass resolve included), full screen and
    windowed, X8R8G8B8/A8R8G8B8/R5G6B5 (d3d8test fsaa: 0 failures). The
    mask also applies with MULTISAMPLE_ENABLE 0 (MULTISAMPLEANTIALIAS
    FALSE, mask 01: one sample's share). Only on the application's own
    multisampled targets; a forced level's chain gets 0xffff (D3D: no
    effect on a single-sample buffer; masks 0 and 1 draw whole). Clears
    and the Z conversion pass set 0xffff first.
- 2026-11-13, **nvinput.vxd: input injection below USER verified in the VM**
  (branch `nvinput` merged, 5cbb2d2; nvagent 1.1 updated over the network).
  Loads dynamically (VMM_GetDDBList: VMM's DDB first, 86 devices; VKD 2.10
  with 25 services, VMOUSE 9.0 with 12). VKD_Force_Keys: Notepad text
  exact; Ctrl+Alt+Del opens Close Program (keybd_event's does not) — while
  that dialog is up Win98 freezes ring-3, nvagent included, so it can only
  be closed from outside (QEMU's keyboard here); the agent then sends the
  pending breaks. inputtest (DirectInput 5 keyboard and mouse): keybd_event
  and mouse_event reach only the window messages; the VxD's keys (b, Up as
  E0 48) and mouse (dx 40, left button) reach DirectInput. Absolute moves
  land on the pixel (corners, centre); positive relative dy goes down.
  Button bits measured: 0x20 left, 0x10 right, 0x08 middle, 0x04 button 4
  (the DDK pages had right and middle swapped; fixed, c5f9222). Motorhead's
  menu: keybd_event's Down does nothing, the VxD's moves the selection;
  quit through its menu with VxD keys, desktop back at 32 bpp. A VxD that
  has posted mouse packets stays loaded until reboot (by design); an
  updated nvinput.vxd needs a reboot.
- 2026-11-13 (evening), **Sega Bass Fishing's "polygons all over the
  place": SHADE_MODEL FLAT flattened the texture coordinates, because the
  backend did not put the pixel program's colour inputs at the
  interpolant SEMANTIC_COLOR names; fixed in the linker's input order,
  the game renders right** (VM, branch p0-hw-bringup; evidence in
  ~/nvlegacy-traces/2026-11-13-bassfishing/: owner-finding4/5 (the
  owner's BMPs), *-before.png / *-after.png from the capture card,
  menu-dp2-trace-before.txt, debugcon-trace-session.log).
  - The owner's report (findings 4 and 5): the main menu unusable, the
    game a mess, stray polygons, elements overdrawn. Reproduced at once:
    the menu was white with coloured wedges where its lake picture
    belongs, the lodge attract scene had huge pink/lavender wedges for
    the sky (menu-before.png, attract-lodge-before.png). The several
    lures in finding 4 are the lure-selection screen, correct (owner).
  - What the game does (a temporary per-call DP2 trace keyed on a
    DrawTrace registry value and a C:\TRACE.NOW trigger file, removed
    again): IDirect3DDevice3 (ContextCreate interface 3), 640x480x16, a
    two-buffer flip chain, a 16-bit Z buffer (lock twin made, never
    locked). Two kinds of DrawPrimitives2 calls, both from vertex-buffer
    surfaces: FVF 0x1c4 (D3DTLVERTEX, rhw 0.01..0.5, z 0.975..0.995,
    flags 0xc) for the 2D layers: the menu is five 128x128 and one
    512x512 textured quads and the text quads; and **FVF 0x112
    (XYZ|NORMAL|TEX1, untransformed, flags 0x8/0x9/0x1c)** with
    SETTRANSFORM (type 1 WORLD and 3 PROJECTION in the DX6 numbering,
    the projection [f 0 0 0][0 g 0 0][0 0 1 1][0 0 -1 0]: near 1, far at
    infinity), WINFO (1 .. 20021), 17 SETLIGHT tokens a frame (lights
    1-15 disabled, light 0 enabled: one directional) and SETMATERIAL for
    the 3D scenes: **the DX7 runtime gives a T&L HAL untransformed
    vertices even on the DX6 interface**, so the hardware transforms and
    clips. TRIANGLESTRIP almost everywhere (16-prim strips, lists of 1-5
    triangles), nothing indexed. States: ZENABLE, ZFUNC LESSEQUAL,
    CULLMODE CCW/CW and NONE, CLIPPING on, FOGENABLE on with
    FOGTABLEMODE NONE, TEXTUREPERSPECTIVE on, stage 0 MODULATE(texture,
    diffuse) point or bilinear, and **SHADEMODE FLAT on most of the
    textured draws** (the menu's quads, the sky and water strips, the
    boat), Gouraud on the lit models.
  - Not the cause: clipping. The clip-space statistics the trace
    computed through the context's matrices show plenty of vertices
    behind the eye (w down to -9282 with w up to 8115 in the same strip,
    strips with all vertices at w < 0) and the hardware clipped them
    all: no draw with rhw <= 0 or z outside [0, 1] on the TL path, and
    the wedges were not at those draws. The menu, all 2D, had them too.
  - The cause: the menu's trace shows every quad in the wedge area as a
    strip of two triangles, MODULATE with a texture, SHADEMODE FLAT, and
    on screen each triangle came out in one colour, the colour of one
    texel (one triangle of a 128x128 lake tile grey-blue, the other
    lavender; the sky strips the same): the texture coordinates were
    flat, the colours (all white here) were not. On the G92 flat
    shading is SHADE_MODEL FLAT, which flattens the COLR_NR interpolants
    from FFC0_ID of SEMANTIC_COLOR (0x1904), i.e. the ones right after
    HPOS and the clip distances; Mesa sets FFC0_ID 4 and its colours are
    always there by varying order ("put front/back colors right after
    HPOS", nv50_program.c). Our linker (shader/backend/nv50/link.c
    assign_fp) laid the FP's non-flat inputs out in the program's
    declaration order, and the fixed-function pixel program declares an
    input when it first reads it: with MODULATE(texture, diffuse) the
    texture coordinate comes first, so FFC0_ID named the coordinate and
    FLAT flattened it. (With SELECTARG1 diffuse, as d3dtest's "flat
    shading" scene, the colour was the first input and it worked; so
    did every Gouraud scene.) Confirmed by the listings: the fix changes
    only `interp` operands (v[0x4] -> v[0x14], the coordinate moved
    behind the colour) in three ps 1.x key listings (`make
    shader-hw-check`, updated and reviewed).
  - The fix: assign_fp places COLOR0, then COLOR1, before the other
    non-flat inputs (flat ones still last). The VP result map follows
    the semantics, so nothing else moves. shader/backend/nv50/README.md
    says so (the "unverified" note of before is gone).
  - Tests (rule 1): d3dtest "flat shading with a texture: colours flat,
    coordinates interpolated" (DX7: MODULATE texture, SPECULARENABLE, a
    colour and a specular per vertex, a strip and a triangle list) and
    "SHADEMODE FLAT with a MODULATE texture" through IDirect3DDevice3
    and IDirect3DDevice2, each 0 pixels differing from the RGB device
    (worst 1). On the fixed build: d3dtest (273 lines), ddtest, d3d8test
    0 failures; `make test`, `make shader-hw-check` 0 failures.
  - The game after: Activision and Sega logos, the lodge with clouds
    and its reflection, the boat, the underwater scene, the cape, the
    main menu over its lake picture with the 3D boat, Arcade mode's
    area select, the lure selection (finding 4's scene, no stray
    polygons) and the fishing at the lodge with the HUD (*-after.png).
    Steering: keys through QEMU's sendkey; Enter during the first
    attract loop's 3D scenes opens the menu and in the menu picks the
    item (EXIT is the last); in the "how to use the lures" loop and at
    the title's transitions Enter only skips ahead; Esc in a game asks
    "Exit to main menu?" in a Windows dialog. Config.exe offers only
    the controller and the music source, no renderer or resolution. Left (OPENPOINTS.md section 2): a white wedge
    under the boat in the boat attract scene and the water surface's
    seam in the underwater scene, both without a reference: the game
    has no software renderer and the DX7 runtime has no switch that
    hands an application the RGB device in place of the HAL (the SDK's
    EnableRefRast only adds the reference device to the enumeration).
- 2026-11-13 (afternoon), **a 16-bit Z buffer's lock converted on the
  card: the depth sampled as a texture by an internal program writes D3D's
  16-bit value into an R16 target in VRAM, bit for bit what the CPU rule
  gives, and M2MF copies half the bytes (3.84 MB instead of 7.68 MB at
  1600x1200): Motorhead at
  1600x1200 127 -> 142 fps, at 1024x768 251 -> 275 fps** (the same race
  in the same boot, the old path switched in by a temporary registry
  value; card tests on vfio-pci with the VM off, `build/shader-gpu
  zconv`; then the VM, branch p0-hw-bringup, commits c9fbec1 and
  6afed94; evidence in
  ~/nvlegacy-traces/2026-11-13-motorhead-zconv-gpu/: debugcon logs of
  the tests and the A/B runs, race-*-card.png / race-*-cpu.png from the
  capture card).
  - **Depth as a texture**: a Z32_FLOAT surface (kind 0x40, tile mode 0)
    through a TIC with COMPONENTS ZF32, R FLOAT, G/B/A UINT, swizzle R R
    R ONE_FLOAT (Mesa's Z32_FLOAT sampler view), TWO_D_NO_MIPMAP,
    NORMALIZED_COORDS clear, and a TSC nearest/clamped returns the
    stored float bit for bit at texel coordinates; the fragment position
    (x + 0.5, y + 0.5) fetches the pixel's own depth. An R32_FLOAT TIC on
    the same memory gives the same bits at the same speed. A depth the
    ROP cleared earlier in the same batch reads right after
    g3d_tex_flush (GRAPH_SERIALIZE, TEX_CACHE_CTL 0x20).
  - **R16_UNORM target**: the ROP writes c = v * fl(1/65535) as v for
    all 65536 v (within 0.008 steps of v: the middle of its bucket). An
    RG8_UNORM target with the bytes as k / 255 was exact too (the
    alternative, not kept).
  - **Bit-exact** (`shader-gpu zconv`, 1600x1200, 1,920,000 depths: every
    v / 65535, the float nearest every rounding edge (v + 0.5) / 65535 and
    two floats on each side of it, 0, -0, 1 and its neighbours, 2, 65535,
    the infinities, quiet, signalling and negative NaNs, denormals of
    both signs, the largest floats, about 1.5 million random bit
    patterns): 0 pixels differ from hal32/d3d/zconv.h into an R16
    block-linear target, through the R32 TIC, into a pitch-linear target
    in VRAM, into one in system memory, and for the ROP-cleared depth.
    The program (shader/frontend/internal.c, 13 instructions): mul and
    add as two instructions (the G92's mad truncates the product), max
    then min (the non-NaN operand: a NaN gives 0 as maxps does), floor
    (the truncation for f >= 0), times fl(1/65535); denormals: the
    flush to zero gives 0, as z * 65535 + 0.5 does on the CPU.
  - **Timings** (1600x1200, best of three batches, kick to fence): the
    pass into R16 block-linear VRAM 0.64 ms (3000 Mpixel/s, about 18 GB/s
    of 4-byte reads and 2-byte writes), into pitch-linear VRAM 1.45 ms,
    **into pitch-linear system memory 19.3-20.2 ms (100 Mpixel/s, 0.2
    GB/s): the 3D engine writing system memory is no way around M2MF**,
    like the 2D engine's 60 MB/s; M2MF of the R16 block-linear into
    system memory 1.34 ms (2.87 GB/s), the raw Z32_FLOAT (the old copy)
    2.64 ms (2.9 GB/s), R16 pitch-linear 1.33 ms (detiling costs
    nothing); the pass and an M2MF copy of unrelated memory with no
    GRAPH_SERIALIZE between them 1.955 ms, their sum: **PGRAPH runs the
    3D pass and M2MF one after the other**, so the pass (0.64 ms) is paid
    in full against the halved copy (1.3 ms saved).
  - The HAL (d3d/zpass.c, d3d/shadow.c zeta_resolve, hal32/README.md
    D1): the pass runs only inside a Lock, or a partial depth fill, of a
    16-bit Z buffer drawn into since its last lock; its R16 target
    (block-linear kind 0x70, 3750 KB at 1600x1200, GPU budget) is made
    at the first such Lock and freed with the Z buffer; TIC and TSC entry
    2047; the two programs compiled at the first such Lock and placed at
    0x7d000 of the VP and FP code segments (the program cache stays
    below); d3dhw_state_lost afterwards (the next draw emits its state
    again). M2MF copies the R16 into the twin in the bands of before;
    the CPU copies each band into the staging rows (the snapshot the
    write-back compares with) while the next is copied. The write-back is
    unchanged (CPU comparison, CPU 16 -> 32 conversion, M2MF up). The CPU
    path stays as the fallback (no 3D context, the target does not fit),
    logged.
  - **Measured** (VM, Motorhead's Time Attack on NeoCity, the car standing
    on the start line, lens flares on, vsync off, Profile 1; card, CPU,
    card again in one race, the CPU path being HEAD's code): 1600x1200
    card 142.0-142.5 fps (7.03 ms a frame, 6.07 ms in the HAL), the lock
    4.06-4.08 ms (3.2 ms of it waiting: the frame's draws about 2 ms,
    then the pass and the copy), PC_SHADOW 1.41 ms of CPU (the snapshot
    copies, behind the copy, and the write-back's comparison 0.7 ms);
    CPU path 126.5-127.0 fps, the lock 4.83 ms, PC_SHADOW 1.99 ms; card
    again 142-143 fps. 1024x768: card 273.5-277 fps, the lock 1.18-1.30
    ms; CPU path 250.8-251.0 fps, the lock 1.65 ms. The final build in a
    later boot: 137.5-138.5 fps at 1600x1200, the lock 3.93-3.96 ms (host
    load moves these, so the A/B pairs are the comparison). The lights as
    with the CPU path: the lamp's flare, the hexagons over the TSL banner,
    the tail-light glows (49 isolated pixels of the frame differ by more
    than 24 between race-1600-card.png and race-1600-cpu.png, capture
    noise at edges).
  - **A quad of constant z does not store exactly z**: d3dtest's first
    version of the new scene drew each of 480 rows as an XYZRHW quad at
    its depth (ZFUNC ALWAYS) and compared the lock with the rule applied
    to the vertex z: 69440 of 307200 pixels one step off (z = 0.5 read
    0x7fff: stored just below 0.5), identical on the CPU path and on the
    card, so the rasterised depth, not the conversion. A depth Clear
    stores the float as given; the scene uses those now.
  - Tests: d3dtest "Z buffer 640x480 locked: 480 cleared depths (0, 1,
    rounding edges and their neighbouring floats) against the CPU's rule"
    (exact, then all 65536 values written through a writable lock, a draw
    with ZFUNC NEVER, read back exactly); the Z-lock scenes of before;
    ddtest, d3dtest, d3d8test 0 failures on the final build, the pass
    absent from the ddtest and d3d8test runs (no Z buffer locks there)
    and present only in d3dtest's Z-lock scenes. Host: test_internal (the
    program in the ISA simulator and the interpreter against zconv.h,
    no mad in its code); `make hw-test` with `shader-gpu zconv check`.
- 2026-11-13, **Motorhead at 1600x1200: the Z buffer lock no longer
  copies back what the game never changed, and the copy and the
  conversion run side by side: the race 68 -> 127 fps (1024x768: 162 ->
  256)** (VM, branch p0-hw-bringup, commits 30e7125, 3fa2f6e, 48da22e;
  vsync off, HAL Profile 1, the car on NeoCity's start straight in a
  Time Attack race, lens flares on; evidence in
  ~/nvlegacy-traces/2026-11-13-motorhead-zlock/: debugcon logs of every
  run, race-*.png from the capture card).
  - The owner's report: smooth at 1024x768, stutters at 1600x1200. The
    game keeps its options in E:\Motorhead\Game\MotorHead.CFG
    (ScreenDimension, LensFlares, ZRead On, ...; read at start, written
    when it quits through its menus): the owner had LensFlares Off, set
    On for every run below; ScreenDimension set in the file (left at
    1600 1200). nvremote kill of the game left GDI at its mode and the
    next start hung without a window: quitting through its menu (Esc,
    Quit to menu, Esc, Yes) is the clean way.
  - Before (HEAD 2068b36): 1600x1200 68.5 fps (flips 68.1 a second),
    14.5 ms a frame, 13.6 ms of it in the HAL. One Lock of the Z buffer
    a frame, flags 0x441 (DDLOCK_WAIT, writable), 10.4 ms: the wait for
    the frame's draws and the M2MF copy of the 7.5 MB depth 6.8 ms, the
    CPU conversion 3.6 ms; before the next draw the write-back: 1.8 ms
    of CPU conversion and a 7.5 MB M2MF copy into the depth. 1024x768:
    162 fps, the lock 3.15 ms. Temporary timings (removed again): draws
    2.9 ms, copy 3.8 ms (2.0 GB/s into system memory), conversion 3.6
    ms; a checksum of the twin: the game changed it in none of about
    2000 writable locks; an Unlock callback: it holds the lock 9-90 us,
    without a rectangle (it reads a few depths). With the lock refused
    (a temporary ZLockOff value): 280 fps at 1600x1200, 3.55 ms a
    frame, 2.75 ms in the HAL (no light pass).
  - The change (d3d/shadow.c, d3d/zconv.h, pb_nv50_m2mf_rows): the
    resolve copies in bands of 512 KB of staging rows (15 at 1600x1200),
    each kicked with its own fence, and converts a band (SSE2) while
    M2MF copies the next; it leaves the 16-bit values in the first half
    of each staging row, and the upload compares the twin with them and
    copies back only the bands that differ. A Blt onto part of the Z
    buffer (DDBLT_DEPTHFILL) resolves first: before, the copy back took
    the twin's stale rest into the depth (all of it, then).
  - After (the committed build): 1600x1200 127 fps (flips 126-127 a
    second), 7.9 ms a frame, 6.9 ms in the HAL; the lock 4.96 ms (the
    first band 1.8-2.2 ms after the call: the frame's draws; the rest
    of the copy at 2.7 GB/s, the conversion behind it); the comparison
    0.7-0.8 ms, "0 of 15 bands changed". 1024x768: 256 fps (flips 252),
    the lock 1.6 ms, the comparison 0.2 ms. The first four locks of a
    race are DDLOCK_WRITEONLY and the game writes the whole buffer then
    (15 of 15 bands copied back, once). Lights as before: the lamp's
    flare, the hexagons over the TSL banner, the tail-light glows
    (race-1600-after.png against race-1600-head.png).
  - Vsync on at 1600x1200: 60.0 fps, every flip shown, on this build;
    the old build also held 60 at the start line and in 12 s of driving
    (2 s windows of 59.4-60.5): the 14.5 ms frames fit the 16.7 ms
    refresh there. With vsync off, 68 fps on the 60 Hz screen means one
    frame in eight never shown (75 of 600, "latest wins"), a hitch about
    every eighth refresh; what the owner saw was probably that, or
    places where the frame took longer (not measured).
  - Measured on the way: the 2D engine detiles the depth into a
    pitch-linear VRAM buffer in 1.1 ms (7 GB/s), but M2MF from there into
    system memory is no faster (2.6 ms for the rest), 110 fps: the
    system-memory side bounds M2MF. Left (OPENPOINTS.md "The Z buffer
    lock's copy"): a 3D pass converting the depth to R16 in VRAM first
    would halve the copy (about 1 ms a frame at 1600x1200).
  - Tests: d3dtest "Z buffer 640x480 locked in bands" (new: three bands,
    depths read in each, a write into band 1 and a partial depth fill
    into band 0 after a draw there, each copied back alone, "1 of 3
    bands" in the HAL log both times; the draw into band 0 is what the
    old HAL's whole-twin copy back after a partial fill would undo, not
    run against it); d3dtest (269 lines), ddtest,
    d3d8test: 0 failures. Host: test_zconv, test_pb_nv50 (make test).
  - The driver's settings persist: at each of the 12 boots of this
    session the VxD loaded the value NVSET had set last ("settings:
    vsync 2 (registry)", and vsync 1 at the one boot after NVSET vsync
    on), after the Start menu's shutdown and after nvagent's poweroff
    alike. The vsync on of 2026-11-12 was a stored value; ddtest and
    d3d8test pass through vsync on cases with SETTINGS_SET, which
    stores, and put the found settings back only when they reach their
    end, so a run cut short leaves a case's value (a likely source; who
    set it then is not in any log kept).
- 2026-11-12, **Motorhead's missing light effects: the game reads its Z
  buffer back every frame for the lens flares, and the HAL refused the
  lock; fixed with a linear 16-bit twin of the Z buffer** (VM, branch
  p0-hw-bringup; evidence in ~/nvlegacy-traces/2026-11-12-motorhead-lights/:
  race-before-no-lights.png, race-after-lights.png,
  race-after-lights-final-build.png, the trace logs).
  - The symptom (owner, 2026-11-11, findings/finding1-*.bmp): no lens
    flare at the gantry light, no hexagons along the flare axis, no
    tail-light glows. Reproduced in a quick race on RedRock at
    1024x768x32 (the game's option screen had 1920x1200 set, which the
    driver has no mode for: "Display mode not available" until set back
    to 1024x768 in graphic options; the owner's setting, left at
    1024x768).
  - A temporary per-draw trace (a DrawTrace registry window of 8
    DrawPrimitives2 calls, removed again) showed the frame: sky with
    ZFUNC ALWAYS at z 0.999 (the game never clears Z), 108 untextured
    INVSRCALPHA/SRCALPHA triangles at the horizon with vertex alpha
    0xd0-0xff (a faint tint, not the lights), the track and cars
    (TEXTUREMAPBLEND MODULATE, X8R8G8B8 textures, fog), then a
    **Lock of the Z buffer** (refused: DDERR_CANTLOCKSURFACE, the
    "2D-era clear" guessed on 2026-11-10 is really the flare visibility
    test: the game reads the depth at each light's screen position),
    then in the next call a state block set and undone without a draw
    (TEXTUREHANDLE 0, ALPHABLENDENABLE, SRCBLEND ONE, DESTBLEND ONE,
    ZBIAS 16, TEXTUREMAG/MIN NEAREST, ALPHATESTENABLE with ALPHAFUNC
    GREATER), the shadow (ZERO/SRCALPHA, black, alpha 0x64, flat), the
    HUD (A1R5G5B5 textures, SRCALPHA/INVSRCALPHA, rhw 100). With the
    lock refused the light pass had **no draw tokens at all**. With the
    lock working, 20 quads follow the shadow's states: texture 202
    (X8R8G8B8 256x256: additive by colour, black transparent),
    ALPHABLENDENABLE with ONE/ONE, SHADEMODE FLAT, FOGENABLE off,
    ZENABLE on at z 0.0 (nearest) with ZWRITEENABLE off, MODULATE with
    vertex colour ffff1200: the flare star, its hexagons and the
    tail-light glows. The alpha-test/ZBIAS block still draws nothing
    (another light type, not on this track).
  - The fix (hal32/surface.c, d3d/shadow.c zeta_resolve/zeta_upload,
    d3d/hw.c, blt.c, pushbuf/pb_nv50.c pb_nv50_m2mf_rect; hal32/README.md
    D1): a 16-bit Z buffer gets a linear R16 twin (its fpVidMem, in
    system memory when the core gives one, else VRAM) and an R32
    staging buffer in system memory. Lock: when the buffer was drawn
    into since the last lock (last_seq moved), M2MF copies the
    block-linear Z32_FLOAT depth raw into the staging buffer, the CPU
    converts float to round(z * 65535) into the twin; a writable Lock or
    a Blt onto the buffer (DDBLT_DEPTHFILL: DirectDraw's emulation
    writes the twin) marks the twin newer, and before the next draw the
    CPU converts it back into the staging buffer and M2MF writes the
    depth. 24/32-bit, stencil and multisampled Z buffers stay refused;
    a multisampled companion is neither resolved nor uploaded.
  - Measured on the way (hal32/README.md D1 keeps the conclusions):
    the 2D engine **refuses a converting blit R32_FLOAT -> R16_UNORM**
    (`gr: DATA_ERROR 00000034`, class 502d method 08dc BLIT_SRC_Y_INT,
    one per blit; R16_UNORM -> R32_FLOAT it accepts; Mesa never puts
    Z32_FLOAT through the 2D engine). The 2D engine **writing system
    memory ran at 60 MB/s** (a raw 3 MB copy 49 ms, the race at 17 fps);
    M2MF does it in 1.1 ms, and the CPU conversion of 1024x768 takes
    1.5 ms (the race then at the 60 Hz vsync rate, "settings gen 0": no
    NVSET run since the reboot). A **VRAM twin written by the CPU
    through BAR1** (uncached 16-bit writes, 1.5 MB a frame) held the
    race below 10 fps: the twin went to system memory.
  - Tests (rule 1): `d3dtest` scenes "Z buffer locked and read, sky
    with ZFUNC ALWAYS, additive alpha-tested flare, Z written back
    (Motorhead's lights)" through IDirect3DDevice3 (L3), IDirect3DDevice2
    with TEXTUREHANDLE (L2) and the DX7 device: the sky at 0.999 with
    ZFUNC ALWAYS, a wall at 0.25, the Z buffer locked and read at two
    points and the depths drawn as marker colours, the flare with the
    game's states (ONE/ONE, Z test on, Z write off, alpha test GREATER
    0x80, point sampling, MODULATE on A4R4G4B4), then a writable lock
    writing 0.125 into a rectangle a quad at 0.5 fails in. HAL against
    the RGB device: 0 pixels differ (worst 1); the depths read 0x4000 /
    0xFFBD on the HAL, 0x3FFF / 0xFFBE on the RGB device (the first HAL
    version read stale memory: surf_of matches the record's cpu address
    against fpVidMem, which the twin had replaced; the first DX7 scene
    put a texel edge on pixel row 9, where point sampling picks
    different texels on the two devices: 16 rows for 8 texels, as the
    MODULATE scene). Final build in the VM: ddtest, d3dtest (267 lines),
    d3d8test: 0 failures.
  - Also seen: a full-screen DirectDraw application **killed** (nvremote
    kill) leaves the scanout on its flip chain's back buffer: GDI is
    alive underneath (the agent's screenshots show the desktop, the
    Start menu works blind) but the monitor keeps the game's last frame
    until the next mode set; the first key after the kill is swallowed.
    `nvremote poweroff` is the clean way to cycle the VM then. The agent's
    `keys` do not reach the game (DirectInput); QEMU's `sendkey KEY 200`
    (held) does, and the menus swallow a key during their transition
    animations.
- 2026-11-10, **open points 9 and 10 in the VM: L6V5U5 bump maps and
  colour keying in Direct3D** (branch op910 cherry-picked; caps kept).
  - 9: L6V5U5 sampled through an X8L8V8U8 copy made on upload: `d3dtest
    bump` 0 failures (du/dv -16..15, L 0..63 through Lock, managed, Load,
    Lock after a draw; worst 1), d3d8test `CheckDeviceFormat L6V5U5: yes`
    and texbem with L6V5U5 (15, -16) = (1, -1) ok. Offered.
  - 10: COLORKEYENABLE discards stage 0's source-keyed texels in the pixel
    program (range compare, kil). First run: no key ever seen: the HAL's
    handle table holds a copy of each surface local without ddckCKSrcBlt;
    pre-DX8 contexts now read the runtime's own local. Then `d3dtest ckey`
    35 lines, 0 failures: DX7, IDirect3DDevice3 and 2, X8R8G8B8 / R5G6B5 /
    A8R8G8B8 (alpha in the key), point and bilinear, managed, keyed texels
    write no depth, SetColorKey after creation (two SetColorKeys between
    draws of one DrawPrimitives2 batch: both draws see the later key, on
    the HAL and the RGB device alike). Cap D3DPTEXTURECAPS_TRANSPARENCY.
  - ddtest, d3dtest (258 lines), d3d8test, d3d8test fsaa: 0 failures.
- 2026-11-10, **legacy Direct3D (DX5/DX6 states) and 16-bpp dithering in
  the VM** (HEAD cb61252 deployed: branch `legacy`/`legacy2`, the caps
  commit kept after the scenes passed).
  - `d3dtest legacy`: 0 failures. Every TEXTUREMAPBLEND value (DECAL,
    MODULATE, DECALALPHA, MODULATEALPHA, COPY, ADD) with A8R8G8B8, R5G6B5
    and A4R4G4B4 textures against the RGB device, through IDirect3DDevice3
    (L3) and IDirect3DDevice2 (L2, TEXTUREHANDLE); MODULATE across
    textures with and without alpha; TEXTUREMAG/MIN, the four mip filters,
    MIPMAPLODBIAS, TEXTUREADDRESS/BORDERCOLOR, ADDRESSU/V apart.
  - Dither: off 0 of 7680 channel values off the ROP's rule, on: the 4x4
    Bayer pattern at 2560 of 2560 pixels, every block within 0.031 step on
    average, X8R8G8B8 unchanged with DITHERENABLE. First runs: the ROP
    writes B5G6R5 as round(255 c) >> (8 - bits) (960 of 7680 values not the
    nearest 5/6-bit step), and its float-to-8-bit rounding goes low within
    ~0.017 above a half-way point (30 of 2560 Bayer pixels); the shader
    now writes the middle of the step's 8-bit bucket. A MODULATE scene's
    first version put texel edges on pixel centres (the test, not the HAL).
  - Caps: dwTextureBlendCaps (the six values) and D3DPRASTERCAPS_DITHER.
  - ddtest, d3dtest (224 lines), d3d8test, d3d8test fsaa: 0 failures.
- 2026-11-10, **the ROP's float-to-8-bit step is not exact near the
  half-way points: up to at least 0.017 above k + 0.5 it still gives k**
  (VM, `legacy2` merged as 947db5d, `d3dtest dither`, the coordinator's
  run). The dither of 215dd26 wrote 255 c = s t - 0.5 (just above the
  half-way point when t is just above a whole step); 30 of 2560 pixels
  came out one step low, all at the three places of each 4-row block
  where 255 c lay 0.0015, 0.0162 and 0.0167 above a q-changing half-way
  point ((6,1) green 0x35 M 14, (20,3) green 0x49 M 15, (33,3) blue 0x88
  M 7, every 4 rows); the next one, 0.0309 above ((36,0) green 0x5d M 0),
  came out right, as did every value below a half-way point. Two models
  reproduce exactly these 30 misses and nothing else: rounding at
  k + 0.5 + d with 0.017 <= d <= 0.030, and truncating c to 12 bits
  before rounding 255 c (scratchpad rop5.py of that session; truncation
  to 11 or 13 bits, plain round-half-down or half-even at 8 bits do not).
  The dither now writes the middle of the step's 8-bit bucket,
  255 c = s q + (s - 1) / 2, which either model maps to q (the program
  computes q = floor(v n + (M + 0.5) / 16) itself).
- 2026-11-10, **the G92's ROP writes a float into a 16-bpp (B5G6R5)
  target as round-to-8-bits, then the top bits: q = round(255 c) >> (8 -
  bits)**, not round(c n) (VM, branch `legacy` merged as eb717b1,
  `d3dtest legacy`, the coordinator's run). The dither scene's undithered
  image (16 flat bands, colours 0x20 + 9k / 0x30 + 5k / 0xC0 - 7k, DX7 HAL
  device, R5G6B5 target) had 960 of 7680 channel values off round(c n /
  255): 6 band-channels of 48 (bands 0, 1, 15 blue, 3 green, 7 red and
  green), exactly the six where c >> 3 (c >> 2 for green) differs from
  round(c n / 255). The first dither, which assumed round(c n), measured
  1710 of 2560 pixels on the ideal pattern and a worst 4x4 average 0.328
  step off; simulating the rule above on that program gives 960, 1710 and
  0.328 as well, while plain truncation of c n gives 23 band-channels
  off, floor(c (n + 1)) 1640 pixels / 0.390, truncation to 8 bits first
  1430 / 0.390 (scratchpad rop.py of that session). So the undithered
  16-bpp output of every program is the 8-bit value's top bits, which is
  up to one step above c n (0x20 -> 4, where 32 * 31 / 255 = 3.89); the
  dither now writes 255 c' = s (v n + (M + 0.5) / 16) - 0.5 (s = 2^(8 -
  bits)), which this rule turns into the ideal ordered dither
  (shader/frontend/dither.c). Verified on B5G6R5 only; BGR5 and BGRA4
  targets are assumed to behave alike (the HAL renders 16-bpp targets as
  B5G6R5). In the same run the legacy scene "MODULATE across textures"
  differed from the RGB device on rows where point sampling hit a texel
  edge exactly (20 rows over 8 texels): the HAL took the next texel row, the
  RGB device the previous one; a test geometry fault, red and blue showed
  MODULATE's alpha right.
- 2026-11-10, **gamma ramps through the head's LUT: GDI, DirectDraw and
  Direct3D 8** (VM, merge of `gamma` bdc87e1 incl. the caps commit;
  `gammatest`: 0 failures, 0 skips).
  - Every API ends in nv50.drv's DDIGammaRamp (export 32, C1_GAMMA_RAMP on
    the native path): GDI SetDeviceGammaRamp, IDirectDrawGammaControl at 8,
    16 and 32 bpp, D3D8 SetGammaRamp at 32 and 16 bpp all logged
    `DDIGammaRamp: set` and `native: gamma set N` (docs/ddi/open-questions
    24 answered: the runtimes go through GDI's device gamma).
  - 16/32 bpp: the LUT armed HIRES (LUT_LO c0000000), the 257 entries the
    ramp as 11 bits << 3 (read back through GAMMA_LUT, 0 wrong); 8 bpp:
    LORES with the palette through the ramp; the identity turns the LUT off
    again (16/32 bpp).
  - Capture card at each HOLD: "half" puts the brightest of 16 grey bands
    at 135,135,135 (8,8,8 the darkest), "channels" at 255,126,0 (R full, G
    half, B none: the channel order is right), the same at 8, 16 and 32 bpp
    and through GDI, DirectDraw and D3D8. The hardware cursor is outside
    the LUT (stays white).
  - Releasing the primary with "half" set: DirectDraw restored the
    identity itself (open question 26); a child killed with the ramp set:
    the identity back 203 ms later (the VxD's reset at process death).
- 2026-11-10, **open points 6-8 in the VM** (commits 32cb209/25998af,
  18bcf8a/5abfb0b, 2fc37b5 as cherry-picked, each deployed and tested
  before the next).
  - 6: a DrawPrimitiveUP of 204 vertices ending at a PAGE_NOACCESS page
    with stride 20 under a 28-byte FVF draws (`stream 0 from user memory:
    204 vertices ... 4080 bytes read`); MultiplyTransform while recording
    a state block acts at once and is not in the block (the first scene's
    expectation, "D3D8 records the product", was wrong: 1336 pixels =
    exactly the at-once picture; Wine's test_multiply_transform agrees).
  - 7: DX7's SetTexture of a mip level or a cube face binds texture
    handle 0 (no texture) in the runtime; the HAL logs that once per
    context; the scene expects untextured quads and passes.
  - 8: `ddtest reclaim`: a child with 6 surfaces and 2 textures (2216 KB)
    leaving by ExitProcess and by TerminateProcess: free video memory
    back to 246784 KB both times, VxD BOs 9 before and after, 0 waiting;
    DirectDraw's own cleanup ran first both times (reclaimed by the VxD:
    0), no BO_OWN error on COM1.
  - ddtest (273 lines), d3dtest, d3d8test, d3d8test fsaa: 0 failures.
- 2026-11-10, **open points 1-5, the log ring and nvagent in the VM** (HEAD
  a5f6c68 + the PM-API fix, deployed; VM started with VM_AGENT_PORT=9898).
  - PM API selector check (item 4): the first boot logged `_GetDescriptor(00c7)
    gave 0000f301:cbd01fff, base 0001cbd0, not _SelectorMapFlat's c281cbd0`:
    nv50.drv's DGROUP lies below 1 MB and the VMM reaches it through the
    system VM's high-linear alias (CB_High_Linear c2800000); the
    cross-check now accepts base + CB_High_Linear for such selectors. Next
    boot: no `pm api` line, the check active, nothing refused.
  - ddtest H0/H1 on a 16-bit desktop (item 2): closed, not ours. GDI's DIB
    engine reads a 5- or 6-bit value v as (v << 3) + 8 (v << 2 + 4 for green)
    from v = 1 on, 0 as 0, the top as ff ("step" rule), and SetPixel writes
    symmetrically one step lower; the words DirectDraw wrote are unchanged
    after GDI read them and pure colours agree both ways, so our 5:6:5 is
    right. `ddtest gdi16`, `ddtest desktop` at 16 bpp: 0 failures (H0/H1
    121 of 121 pixels), at 32 bpp the full ddtest as before.
  - Caps (item 3): `d3d8test limits`: a 4096x4096 A8R8G8B8 texture created,
    filled, sampled every 64th texel and 1:1 at the far corner; WRAP on a
    16x16 texture at texel indices 0..63, 8128..8191, -8192..-8129: all ok.
  - VRAM budgets (item 5): "241 MB for Windows' surfaces, 701 MB for the
    GPU's own copies"; a 1024x1024x32 texture and render target each take
    4096 KB of GetAvailableTextureMem at creation, the same after drawing,
    0 after Release. ddtest, d3dtest, d3d8test (326 lines), d3d8test fsaa:
    0 failures.
  - Log ring: `log: ring of 1024 KB`, `LogTo 0 (automatic, QEMU's
    debugcon), port 0xE9 reads e9` (the readback detection holds in QEMU).
    nvlog over nvagent wrote C:\NVLOG.TXT (1362 lines with time stamps).
    With LogTo 2 (the bare-metal path): only 4 lines reached debugcon after
    the reboot; the ring held the VxD's lines, 13 `nv50drv:` and, after
    `d3dtest fsaa`, 374 `nv50hal:` lines. The test tools still wrote port
    0xE9 directly (being changed).
  - nvagent: ping, screensize, ls, put, get (141 KB), run (--wait, exit
    code), type into Notepad, click (Display Properties' tabs and combo
    boxes land on the pixel), GDI screenshot, `/install` (RunServices) and
    reboot: the agent answered again 20 s after the reboot.
- 2026-11-10, **Motorhead's "VM crash" was the HAL's ContextCreate
  reading a DX5 application's surfaces as interface objects; fixed, the
  game runs. Deus Ex's save-game hang not reproduced** (VM, driver of
  HEAD plus the fixes below, headless through vmctl.py, QEMU's SB16 on).
  - Motorhead (patch p3.1 on E:, data track ~/win98/motorhead.iso in the
    CD drive): intro videos and the 640x480 menus ran, the quick race's
    mode set to 1024x768x32 and the HAL logged `ContextCreate: enter:
    interface 1, dd 933cf970, target 933d05d8, z 933d393c` and then
    `locals 933d06b0 933d3a14, more 00000003 00000003` from a temporary
    trace: the "interface object" branch for `dwhContext < 3` took the
    surface *local* the runtime passes for an interface object, its
    `lpGbl` for `lpLcl` and the global's reference count (3) for
    `lpSurfMore`; the dereference killed the game's process inside the
    callback (DDHELP's cleanup, `ContextDestroyAll (pid fffd4151) ...
    ContextCreate (pid fffd09fd) is inside for 0 ms`, followed within 8 ms
    of the entry). With DirectDraw's lock held at that moment the desktop
    never repainted again: the clock stopped, Ctrl+Alt+Del did nothing in
    30 s, the guest CPU idled in HLT (`info registers`), the VxD kept
    logging the cursor and the fan; QEMU was fine. That is the owner's
    "crashed the VM on load". Twice reproduced (the first time without
    the trace), evidence in ~/nvlegacy-traces/2026-11-10-motorhead-freeze/
    (debugcon.log, serial.log, screen.png of the frozen desktop with the
    game's last frame in the top third). The `dd` value equals the local
    `DestroyDDLocal` later names, so the runtime fills the DX7 form of the
    structure for a DrawPrimitives2 driver whatever the application's
    interface (docs/ddi/d3d-handshake.md). Fixed in `hal32/d3d/context.c`
    (locals for every interface, the DirectDraw local kept, so the
    handle table works for DX5/6 contexts too). With that the race
    rendered, but untextured: the game names stage 0's texture with
    `D3DRENDERSTATE_TEXTUREHANDLE` and the runtime puts the
    CreateSurfaceEx surface handle there (`TEXTUREHANDLE 210 -> stage 0`,
    210, 158, 74, 176 all handles its textures were created with; no
    `TextureCreate` callback involved, docs/ddi/open-questions.md 18);
    `d3d_set_rs` binds stage 0 from it for interfaces below 3
    (`hal32/d3d/draw.c`). Then the race is right: textured track, walls,
    sky, signs, HUD with speed and lap times, the car driven (99 km/h,
    gear 3), the pause menu, back to the main menu and the exit to
    Windows clean (`DestroyDDLocal`, desktop repainted). About 128 fps in
    the race, 2300-2500 flips a second in the menus (vsync off). The game
    locks its Z buffer every frame (the 2D-era clear): refused with
    DDERR_CANTLOCKSURFACE as before, now logged 8 times instead of 15000
    (`hal32/surface.c`); the picture does not suffer. Captures in the
    evidence directory: race-fixed-start.png, race-fixed-driving.png,
    race-untextured-before-texturehandle.png.
  - Deus Ex (E:\DeusEx, v1.112fm, D3DDrv at 640x480x16, UseDirectSound,
    digital music): started from the Run dialog, the "Recovery Mode"
    dialog from the owner's 2026-11-09 hang dismissed with "Run Deus Ex",
    the intro skipped, Load Game: "NYC - Liberty Island" loaded in under
    15 s and played (HUD, inventory, mouse look, Liberty Island at night);
    from the game's own menu "UNATCO Training Course" loaded too; after
    Exit and a fresh start Liberty Island loaded again. 4 of 4 loads
    (captures in ~/nvlegacy-traces/2026-11-10-deusex-loads/), no
    HAL anomaly logged (the HAL's log budget hides the level's texture
    creation; the flips lines are capped at 6 a chain). What the owner's
    two hangs have that this has not: the host keyboard and mouse
    attached through evdev and a human at the monitor; the 2026-11-07
    session ran at 1024x768x32. The 2026-11-09 trace was re-read: its
    `SwitchToBgnd` / `native_release` are Ctrl+Alt+Del's "System is busy"
    text screen (its screen.png), pressed after the hang; the last HAL
    lines before that are the menu's flips at 400-950 a second and the
    load dialog's A1R5G5B5 UI textures (1477-1479, the same sequence this
    session logged as textures 102-104), nothing of the level, so the
    game blocked before it created a level texture. The game's
    DeusEx.log is cut at 4096 bytes (never flushed) and ends in the D3D
    caps. The HAL has no wait that sleeps (every wait spins and times out
    in 2 s with a log), so an idle guest with the game "Not responding"
    waits elsewhere: USER/Win16 lock, DirectSound (QEMU's SB16 through
    PipeWire on the host, active in this session too), the game.
    Not ours by this evidence, not closed either (OPENPOINTS.md §1).
    Steering the game headless: in its 640x480 menus the pointer moves
    1.5 pixels per PS/2 mickey from the top-left corner (vmctl.py's
    `click` overshoots), the save list takes the arrow keys, the buttons
    take the mouse; scratchpad gclick.sh of this session.
  - After the HAL changes, on the card in the VM: `d3dtest` 0 failures,
    `d3d8test` 0 failures (0 known), `ddtest` 0 failures; `make test` on
    Linux passes (the DDI layout checks among them).
- 2026-11-10, **the last two FSAA gaps closed: A8R8G8B8 multisampled, the
  application's 4x/8x Z buffers compressed** (VM, HEAD 7971d62 deployed).
  `d3d8test fsaa` 0 failures with the new A8R8G8B8 back-buffer scenes (full
  screen with D24S8, windowed with D16, 2x/4x/8x: every judged edge pixel
  blended, MULTISAMPLEANTIALIAS FALSE binary); the caps now include
  A8R8G8B8. The HAL logs "CreateSurface 640x480: 4x Z buffer compressed
  (kind 62, 9600 KB, GPU only)" for every explicit 4x/8x Z buffer (a 4 KiB
  CPU_MAP stand-in keeps fpVidMem; Z buffers are never locked). ddtest,
  d3dtest, d3d8test full runs: 0 failures, line counts as before.
- 2026-11-10, **4x with colour and Z compression in the VM: 3DMark2001 SE
  12249** (HEAD f851205 deployed; the HAL logs "Z companion ... kind 42
  compressed" / "43 compressed"; `d3d8test fsaa`, `d3dtest fsaa` 0
  failures). 4x: 9259 uncompressed -> 10338 colour compressed -> 12249
  colour and Z. Dragothic high 111.8 (96.3 / 89.1), Lobby 145.2/98.8
  (120.7/78.9; 104.6/71.6), Nature 62.3 (55.9 / 49.1), fill rate
  2305.2/11888.3, high polygon 96.1/62.5, EBM 203.5, DOT3 114.9, VS 128.7,
  PS 332.6, APS 171.3, sprites 15.1 (1x on a quiet host: ~23000). The
  owner decided the same day: no typed VRAM heap, Z stays Z32_FLOAT
  (OPENPOINTS.md section 5).
- 2026-11-10, **Z compression for 4x/8x: Z32 and Z32_S8_X24 SINGLE pass,
  1.9-3.7x the depth fill rate** (docs/fsaa-compression-plan.md C4, card
  on vfio-pci, VM off, `build/shader-gpu comp zeta ...` one mode a
  process, `bw z` twice back to back on a quiet host, within 1 %).
  - No reference compresses Z32_FLOAT / Z32_S8_X24 (Mesa allocates 0x40 +
    ms / 0x60 + ms without the bits, envytools' zeta table is a TODO); the
    core's experiment switch `comptag_zeta_try` let kinds 0x4x/0x6x take
    COMPRESS. The scene: colour, Z 1.0 and stencil 0 cleared, LESS with
    writes over three overlapping triangles (sloped Z, intersections), a
    Z-tested quad without writes; for Z32_S8_X24 also stencil REPLACE/INCR
    and two stencil-tested quads. Read back: colour by the 2D copy and the
    resolve, the Z buffer's bytes by M2MF.
  - **Z32 (0x42 4x, 0x43 8x) SINGLE and DOUBLE, Z32_S8_X24 (0x62, 0x63)
    SINGLE: pass**, 0 checks failed each: colour, resolve and Z bytes
    identical to the uncompressed run with ZETA_COMP_ENABLE 1, again after
    0, and with the colour target compressed too (kind 78/79, the HAL's
    case); stencil results identical (magenta = stencil 1 drawn in the
    same 24539 elements at 4x). Blocks are stored compressed: through an
    uncompressed alias 4013 of 4096 GOBs (4x Z32 SINGLE), 4096 of 4096
    (DOUBLE), 8177 of 8192 (4x Z32_S8 SINGLE) read other than the decoded
    Z. **ZETA_COMP_ENABLE 0 makes the ROP write plain Z blocks** (alias
    identical, 0 GOBs), as RT_COMP_ENABLE does for colour.
  - **Z32_S8_X24 DOUBLE traps**: at the first draw `TRAP_PROP - TP 0..7 -
    00000200 [ZETA_STORAGE_TYPE_MISMATCH]`, address 0, two PGRAPH
    interrupts, at 4x and 8x; the channel and the card stayed usable (the
    next processes ran normally). So PGRAPH validates the compression mode
    against the Z kind, and SINGLE is a mode it accepts on 0x6x.
  - Stale cells: a compressed Z buffer on cells the compressed colour
    target had, over VRAM holding the previous Z, drawn once without a Z
    clear: no fault (colour differs, undefined depth as expected); the
    full scene after it identical.
  - `bw z` (1024x768, 64 quads, colour kind 78/79 compressed at 4x/8x,
    Mpixel/s; write = LESS with writes, every quad nearer; pass = LESS, no
    writes, in front; reject = behind the clear, Z reads only):

    | level, Z | uncompressed write / pass / reject | SINGLE | gain |
    | --- | --- | --- | --- |
    | 1x Z32 (0x40) | 1754 / 2673 / 5292 | 3491 / 4001 / 10284 | 2.0 / 1.5 / 1.9x |
    | 1x Z32_S8 (0x60) | 1681 / 2538 / 4627 | 2851 / 3455 / 9846 | 1.7 / 1.4 / 2.1x |
    | 4x Z32 (0x42) | 556 / 896 / 1250 | 1222 / 2053 / 4047 | 2.2 / 2.3 / 3.2x |
    | 4x Z32_S8 (0x62) | 503 / 852 / 1101 | 962 / 1575 / 2538 | 1.9 / 1.85 / 2.3x |
    | 8x Z32 (0x43) | 281 / 473 / 616 | 745 / 1336 / 2275 | 2.65 / 2.8 / 3.7x |
    | 8x Z32_S8 (0x63) | 268 / 463 / 565 | 630 / 1043 / 1717 | 2.35 / 2.25 / 3.0x |

    DOUBLE on Z32 measures the same as SINGLE (1221 / 2050 / 4037 at 4x),
    so SINGLE everywhere (half the cells). 1x on 0x40/0x60 with tags is
    measured only (correctness not run at 1x; the HAL's 1x Z is the
    application's CPU-mappable buffer). The uncompressed Z32_S8 rows sit
    above the bus peak on an 8-bytes-a-sample model (37 GB/s at 1x
    reject) and barely below Z32: the ROP evidently does not move the X24
    half of an element when stencil is off (inferred from the numbers).
  - Done from it: the core's table gives 0x42/0x43/0x62/0x63 SINGLE
    (0x40/0x41/0x60/0x61 stay refused), the HAL's 4x/8x Z companions
    request COMPRESS with the uncompressed retry (hal32/d3d/shadow.c,
    not yet run in the VM); `make hw-test` runs `comp zeta single`.
- 2026-11-10, **colour compression for 4x/8x: 3.5x / 5x the fill rate on
  the card, 3DMark2001 at 4x 9259 -> 10338** (docs/fsaa-compression-plan.md
  C0-C3 on the card on vfio-pci after a VM session, C5 in the VM; HEAD
  2898fc6).
  - C0 `shader-gpu bw`: boot clocks core 399.6 / shader 810.0 / memory
    399.6 MHz, peak 25.57 GB/s at 256 bit; 2D fill block-linear 23.3
    GB/s, pitch-linear 17.4; 3D full-screen quads uncompressed 1x 5835 /
    2x 2890 / 4x 1430 / 8x 702 Mpixel/s, all 22.5-23.3 GB/s: bus-bound.
    3D into a pitch-linear target only 516 Mpixel/s (2 GB/s).
  - Tag RAM: NV_PFB_COMP_MAX_TAG 0x100320 = 0xfbf, 4032 cells (one per
    64 KiB page in SINGLE mode: 252 MiB compressible), set by the
    hardware/VBIOS, nothing to initialise.
  - C2 `shader-gpu comp render|write2d|exhaust|stale`: 0 checks failed.
    Kind 78 (4x) / 79 (8x) with PTE COMPRESSION SINGLE and TAG: the
    picture read through the 2D engine, M2MF and the 2D resolve is
    byte-identical to the uncompressed run; through an uncompressed alias
    (and BAR1) 1349 of 4096 GOBs (4x) read raw compressed sectors, so the
    blocks are really stored compressed and a CPU mapping must be refused;
    RT_COMP_ENABLE 0 makes the ROP write plain blocks; the 2D engine
    writes plain blocks into a compressed surface and the 3D engine draws
    over them correctly; exhausted cells fall back to uncompressed and
    come back after frees; cells reused from a freed BO read the stored
    pattern before the first write and nothing wrong after it.
  - C3 compressed: 4x 5052 Mpixel/s (3.5x; blended 2180 vs 639), 8x 3503
    (5x; blended 1704 vs 325); kind 78 at 1x/2x with tags: no change (5901
    / 2896), so 1x/2x stay uncompressed.
  - VM, the HAL's 4x/8x 32-bpp shadows compressed ("kind 78 compressed"):
    `d3d8test fsaa`, `d3dtest fsaa` 0 failures. 3DMark2001 SE at 4x:
    **10338** (9259 uncompressed): fill rate 2266.4/11088.0 (742.5/4409.1),
    Lobby 120.7/78.9 (104.6/71.6), Dragothic high 96.3 (89.1), Nature 55.9
    (49.1), high polygon 88.8/58.5 (84.1/56.4), EBM 181.6, DOT3 100.6, VS
    120.2, PS 251.5, APS 140.2, sprites 15.0. The game scenes gain 10-16 %:
    the uncompressed Z32_S8 companion (8 bytes a sample) is now the larger
    stream (C4).
- 2026-11-10, **DX8 multisample types advertised (F6); the tab full width
  with the frame limit as a slider in fps** (VM, builds of
  bbf9a24 and 0f5040d + the d3d8test fix, deployed).
  - Caps: D3DMULTISAMPLE_2/4/8_SAMPLES on X8R8G8B8, R5G6B5, D16, D24X8,
    D24S8 (not A8R8G8B8: no scene). `d3d8test fsaa` explicit scenes, 0
    failures: full screen X8R8G8B8 with D24S8 and D24X8, R5G6B5 with D16,
    windowed X8R8G8B8 with D16 and D24S8, each at 2x/4x/8x: every judged
    edge pixel blended, MULTISAMPLEANTIALIAS FALSE binary. With the caps
    on: ddtest, d3dtest, d3d8test full runs as before (0 failures).
  - Frame limit `fps_max` (0 none, 15..200 in 5s; fps_div retired):
    `ddtest vsync` 0 failures in a 640x480 75 Hz mode: vsync off 120 fps
    -> 119.9 a second, NOVSYNC 90 -> 89.9, application vsync 45 -> 45.2
    (by time), 25 fps -> 25.1 (every 3rd refresh, counted), vsync on with
    120 -> 75.4 (the refresh); `d3d8test present` 0 failures.
  - Tab: the page 256 DLU fills the sheet's width (same as the General
    page); the trackbar draws, arrow keys move it in 5 fps steps, the text
    reads "at most 120 fps (2x of 60 Hz)", Apply logged "SETTINGS_SET gen
    23 -> 24: ... fps 120 (0 none)". The display note fits one line now.
  - The owner, same day: the slider with 3DMark2001, and Max Payne with
    4x antialiasing and the advertised multisample types: "All good".
- 2026-11-10, **FSAA in the VM: forced 2x/4x/8x right, 3DMark2001 at 4x
  scores 9259 (bandwidth: no compression yet)** (VM, HEAD 0f6d138 built
  and deployed, host quiet, capview --no-window).
  - `d3d8test fsaa` and `d3dtest fsaa`: 0 failures. Forced 2x/4x/8x on a
    640x480x32 flip chain: 0 pixels off the sample-table model, every
    judged edge pixel blended (142/143/95; at 8x two sample positions lie
    on the scene's diagonal edge, so the test leaves the diagonal out),
    MULTISAMPLEANTIALIAS FALSE gives binary edges, Lock of the back
    buffer between draws keeps the antialiased edges and the pixels
    written through Lock. Kinds 70/78/79, Z companions Z32 kind 41
    (Z32_S8 kind 62 at 1024x768 in 3DMark).
  - `fsaa app`: ddtest, d3dtest, d3d8test full runs as before (257 / 145
    / 309 lines, 0 failures).
  - F5: with R5G6B5 advertising bits 2|3 the runtime's
    CheckDeviceMultiSampleType said 2:no 3:yes 4:yes (full screen and
    windowed): bit n - 1 = D3DMULTISAMPLE_n_SAMPLES
    (docs/ddi/d3d-handshake.md). No GETMULTISAMPLEQUALITYLEVELS seen.
  - 3DMark2001 SE default benchmark with `fsaa 4`: **9259** (1x on a
    quiet host ~23000, entries below). Lobby 104.6/71.6 (1x 333.6/185.7),
    Dragothic high 89.1, Nature 49.1 (135.1), fill rate 742.5/4409.1
    (2969/13523), high polygon 84.1/56.4 (143.2/80.6), EBM 163.5, DOT3
    87.4, VS 114.1, PS 206.0, APS 122.2, sprites 14.7. Single texturing
    is exactly a quarter: 742 M x 4 samples x 8 bytes = 2969 M x 8 bytes,
    the fill test is bound by memory bandwidth and every sample is
    written in full. The MS kinds are allocated without compression tags
    (Mesa uses the compressed kinds, e.g. 0xf8 for 4x colour): the next
    FSAA step. Lobby's frames on the capture card look right (shot of
    the scene at 105 fps, edges smooth; the capture is scaled and JPEG,
    the pixel tests are the evidence).
- 2026-11-10, **FSAA step F1: multisampling and the 2D resolve on the
  card match the model, nothing to change** (`build/shader-gpu msaa`,
  card on vfio-pci right after a VM session, HEAD 067c0d0; then `make
  hw-test`, every suite as before, "hw tests passed").
  - 2x/4x/8x targets 128x64 / 128x128 / 256x128 elements, colour kinds
    70/78/79, Z32F kinds 41/42/43, MULTISAMPLE_MODE 1/2/3: the clear
    reaches every element with MULTISAMPLE_ENABLE 0 and 1.
  - Sample positions (1/16 pixel, element order of the block) are Mesa's
    nv50 table, each pinned by ~46 000 edge tests with 0 mismatches and a
    single candidate: 2x (4,4) (c,c); 4x (6,2) (e,6) (2,a) (a,e); 8x
    elements (0..3,0) = samples 0,1,4,5 at (1,7) (5,3) (9,5) (f,1),
    elements (0..3,1) = samples 2,3,6,7 at (3,d) (7,b) (b,f) (d,9).
  - Conformance triangle: coverage counts, per-sample in/out and Z
    elements as the table says; MULTISAMPLE_ENABLE 0 draws whole pixels
    by the centre rule (0 of 48 centre-on-edge pixels drawn).
  - Resolve with the 2D engine's bilinear BLIT (corner origin, phase 0,
    Mesa's nv50_blit_eng2d): max error 1 against the box mean at
    2x/4x BGRA8, 4x B5G6R5 and 8x (two passes through a 2w x h
    intermediate); every other origin/phase of the sweep is worse (12 to
    215). The upload (point-sampled replication) is exact under both
    candidate rules; the HAL's centre rule stays.
  - Log: scratchpad msaa1.log / hwtest.log of the session (all lines
    "ok").
- 2026-11-10, **the "10-11 starts a second" in 3DMark2001's title and
  loading windows are a loading pause, not a stutter** (VM, HEAD eed2e59
  plus a temporary per-flip trace in hal32/flip.c, registry FlipTrace,
  first 1536 flip events of each of the first two chains, vsync off,
  EIZO at 60 Hz; the patch is kept outside the repo, not committed). The
  flip log's window "600 in 7171 ms, 66 starts written" holds a pause of
  4.0 s in which 3DMark makes no Flip at all (both chains: 4005 and
  4006 ms), plus 0.4-0.6 s before the first flips. While it flips it
  flips every ~1.3 ms (each Flip waits ~1.1 ms in `flip_lead`, 3 HAL
  entries a frame), the take is seen within ~1 ms of the take line on
  the counter, and a start is written every 14-17 ms (the next queued
  frame after each take; GPU wait at the write ~2.5 ms): one per
  refresh. The 600-flip statistics average over the pause; the driver
  side needs nothing.

- 2026-11-10, **the 3DMark2001 "regression" 23284 -> 21389 is the host,
  not the driver** (bisection in the VM, four full default-benchmark
  runs, vsync off, 1024x768x32, EIZO primary at 60 Hz, second screen off
  for the run; builds in separate worktrees, deployed over the transfer
  disk). The game tests, the only ones that make the score, are
  CPU-bound in the single-vCPU guest and part of the time GPU-paced
  (profile: pushbuffer waits 0.1-0.7 ms of a 2.7-7 ms frame), so they
  move with whatever else the host runs; fill rate, polygons and the
  shader tests do not.
  - Run 1, e280f15 (the owner's build) with capview's ffplay window and
    gnome-remote-desktop running (ffplay ~45 % of a core, all four cores
    at the 3.4 GHz all-core turbo): **21755**; Car Chase 317.5/141.9,
    Dragothic 311.6/171.6, Lobby 319.3/165.7, Nature 134.3, fill
    2985/13492, HighPoly 140.3/81.1, EBM 528.8, DOT3 274.9, VS 152.3, PS
    231.6, APS 275.1, sprites 11.2. Same as HEAD's 21389 in the same
    conditions (the main session's run, Dragothic 306.3/169.6, Lobby
    308.7/161.1). VS and PS at half speed were a one-off (the VS chain
    alternated 283 and 119 fps windows, both writing one start a
    refresh); runs 2-3 have them normal.
  - Run 2, e280f15, same configuration, capview `--no-window` (only
    ffmpeg writing latest.jpg, no remote desktop; host 58 % idle), HAL
    Profile on: **22969**; Car Chase 316.3/155.2, Dragothic 325.3/184.9,
    Lobby 333.6/185.7, Nature 135.1, fill 2969/13523, HighPoly 143.2/80.6,
    EBM 525.9, DOT3 273.0, VS 294.7, PS 649.0, APS 274.8, sprites 11.8:
    the owner's 23284 within 1-2 % per test. The high-detail game tests
    gain the most from the quiet host (Lobby high +12 %, Dragothic high
    +7 %, Car Chase high +8 %), the low-detail ones 0-4 %, Nature 0.
  - Run 3, HEAD 71b78a8 (fan modes, refresh rule, anisotropy caps, point
    sprites), same quiet configuration, Profile on: **22961**; Car Chase
    317.0/156.4, Dragothic 324.2/184.2, Lobby 333.3/185.3, Nature 135.0,
    fill 2987/13432, HighPoly 143.2/80.7, EBM 528.2, DOT3 273.1, VS 296.4,
    PS 650.1, APS 274.7, sprites 37.0. The HAL's profile per frame is the
    same as e280f15's in every category (Car Chase low: 2110 vs 2080
    us/fr in the HAL of 2959/2968, const 311/313, vtx 479/478, prog
    79/79): the point caps (f17a49c) and the anisotropy cost nothing
    measurable. Refresh 75 vs 60 Hz and the second head were not needed
    to explain anything and were not run.
  - Run 4, the review's stutter fix ca362fd (`flip_lead`: a Direct3D Flip
    under latest wins waits for the fence of the Flip two before it, so
    the CPU runs at most 2 frames ahead; PerfOff 0x80 lifts it) on
    71b78a8, same quiet configuration, Profile on: **22979**; Car Chase
    317.5/156.1, Dragothic 323.9/184.5, Lobby 333.6/185.8, Nature 135.0,
    fill 2993/13507, HighPoly 143.1/80.6, EBM 528.5, DOT3 272.7, VS 295.9,
    PS 653.0, APS 273.9, sprites 37.0: no cost anywhere. The flip log per
    600 flips: fill rate multi-texturing 268 fps with **60 starts a
    second** (HEAD: 16-20/s, the stutter of OPENPOINTS), 331 of 600 flips
    held to 2 frames ahead; single-texturing 252 starts for 1168 flips
    (HEAD 92 for 1190); the game tests 59-60 starts/s with 0 held (Lobby
    low 474 held in one window, no loss). Still only 10-11 starts/s in
    3DMark's title/loading windows (~100 fps, ~480 of 600 flips held;
    HEAD 3-6/s): a residual case for the flip path.
  - So: when a benchmark is to be compared, start capview with
    `--no-window` (ffplay alone decodes 1080p30 MJPEG on a second core),
    log out of the remote desktop, build nothing on the host, and record
    `top` during the game tests. The host shows ~20 % system time with
    qemu at 100 % of a core (half the vCPU's time in the host kernel);
    `perf kvm stat` needs root (perf_event_paranoid 4), a one-off for the
    owner to count the exits. The HAL's own levers stay the vertex copies
    (`vtx` 0.4-2.6 ms/fr) and the pushbuffer waits.
- 2026-11-09, **hardware point sprites in the VM**: d3d8test 0 failures
  with the new point scenes (POINTSIZE incl. 64, per-vertex PSIZE,
  MIN/MAX clamps, POINTSPRITEENABLE with the quadrant texture: top-left
  red as the texture, POINTSCALEENABLE A/B/C, vs 1.1 oPts incl. the
  clamp) and the caps `MaxPointSize 64, FVFCAPS_PSIZE yes`. 3DMark2001 SE
  Point Sprites, vsync off: **12.0 -> 35.8 MSprites/s** (owner's Radeon
  X800: 74.9; the rest is most likely the per-frame copies of the DX8
  vertex buffers from system memory and the boot clocks). The full run
  scored 20029 with the EIZO as primary at 75 Hz and the capture card as
  a second screen on head 1 (two heads scanning out at the boot memory
  clock; the owner's 23284 was taken in his own configuration).
- 2026-11-09, **fan modes, refresh default, anisotropy in the VM**: boot
  `therm: ... 73 % now`, `fan mode auto`, 27 % reached at 39 C; `nvset fan
  fixed 40` -> `fan 40 % (target 40 %, fixed 40 %, reached)`; `nvset fan
  vbios` -> `do not control: ... 73 % (period 4155, duty 3033), not driven
  from now on`; `nvset fan auto` -> back to 27 %. The EIZO as primary with
  Windows asking 85 Hz: `85 Hz asked, port 2's screen takes 75 Hz` (its
  EDID range), set at 75. d3d8test 0 and d3dtest 0 with the anisotropy
  scenes and caps (contrast in the farthest band 1x 0, 2x 0, 4x 0, 8x 10,
  16x 66 of 127); ddtest 0 after its vsync checks were made to follow the
  measured frame (they assumed 60 Hz; the EIZO runs 75: 60 waits in 800
  ms, want 799).
- 2026-11-09, **the fan registers under nouveau, diffed against
  core/therm.c (rule 5; drivertab-plan T4)**. VM off, card bound to
  nouveau with `nvlegacy-gpu-bind nouveau` (host kernel 7.0), read with
  `nvapeek` and hwmon, then back on vfio-pci; the dump with nouveau
  driving the fan is ref/dumps/2026-11-10-nouveau-fan.txt (the usual
  `nouveau-dump.sh` ranges plus PNVIO 0xe000-0xefff and PTHERM
  0x20000-0x20fff).
  - First bind: the card came from our driver at 27 % (period 4155, duty
    1122 = 0x462, 0xe100 = 0x5910). nouveau read 27 %, its AUTO target at
    48 C, and wrote nothing (fan.c nvkm_fan_update returns when the duty
    already matches): hwmon pwm1 27, pwm1_enable 2 (AUTO), pwm1_min 27,
    max 100, temp1 48 C; 0x20400 = 0x30 (48 C, the same reading);
    auto_point1 90 C, max 95, crit 105, emergency 110 C.
  - Second bind, after `nv50tool poke e118 80000bd9` (the VBIOS's 73 %):
    nouveau stepped 73 -> 48 -> 33 -> 27 % within 10 s (3 % a second
    going down: its 1 s therm poll calls nvkm_fan_update each time, so the
    VBIOS's 2500 ms slow-down period does not hold; ours keeps 3 % per
    2.5 s) and wrote **period 4166 (0x1046)**, its pwm_clock / pwm_freq
    (0x410c = 2, 0xc040 = 0x2c801c33 bit 23: 100 MHz >> 2 x 10 / 24 /
    2500 Hz), with duty = (divs x percent + 99) / 100: 48 % = 2000
    (0x7d0), 33 % = 1375 (0x55f), 27 % = 1125 (0x465), written with bit 31
    (it reads back clear). 0xe100 = 0x5910 throughout (GPIO 4 in PWM
    mode, bit 4; bit 20 clear), as the VBIOS leaves it.
  - **Ours writes the same**: `nv50tool therm auto|fixed N|vbios [s]`
    (new; core/therm.c over VFIO, the PWM put back as found at the end):
    at 44 C auto on the first bind's state wrote period 4155, duty
    0x80000462 (27 %), 0xe100 0x5910 unchanged; on nouveau's state (period
    4166) it keeps 4166 and writes 0x465 for 27 %, nouveau's own value;
    `fixed 40` stepped 27 -> 40 % in 2.5 s (0x67e of 4155). The one
    difference is the period: we keep what we find (the VBIOS's 4155 after
    POST), nouveau computes 4166 when it writes; 0.3 % of the frequency,
    no difference in duty (the same rounding).
  - nouveau programs the thermal alarms (0x20480 = 0x6e 110 C shutdown,
    0x204c0 = 0x69 105 C critical, 0x204c4 = 0x5a 90 C fan boost, 0x20414
    = 0x5f 95 C downclock); we do not (no PBUS therm interrupt handler;
    the polled curve goes to 100 % from 90 C).
  - The card was left at the VBIOS's power-on values (period 4155, duty
    3033 = 73 %) with `nv50tool poke` after the checks.
- 2026-11-09, **APS horizon lines: closed, not ours.** The owner ran the
  same test on a Radeon X800 Pro (native ps 1.4 path): the same 1-px
  lines at the horizon. They are 3DMark2001's own (the water mesh open at
  its far edge, the alpha-tested vegetation behind it transparent there,
  as the exact D3D model of the captures showed). The instrumentation of
  the search (PsDebug 0x800..0x1000000 experiment bits, the 0x100000
  capture in hal32/d3d/capture.c, tools/gapcheck) was removed again; the
  HAL is back to its state before the search. Kept: d3d8test's 12
  alpha-test scenes (mipmapped DXT1/DXT5) as regression tests. The
  captures and analyses stay in ~/nvlegacy-traces/2026-11-09-aps-capture/.
- 2026-11-09, **APS horizon lines: where they come from (captures v3/v4,
  ~/nvlegacy-traces/2026-11-09-aps-capture/)**: the 1-px dark-blue lines
  are pixels no fragment covers. In exact D3D arithmetic (gapcheck: the
  water's vs 1.1 tokens and our compiled program agree to 3e-6; D3D
  top-left rule; snapping 1/256..1/4 px) the water mesh has cracks at its
  far edge (7 T-junctions, 134 open edges), and the objects drawn after
  it cover most of them; the rest lie under alpha-tested sprites
  (vegetation, DXT5 128x128/256x128 with full mip chains, GREATEREQUAL
  0x80) whose texture alpha is below the reference there. Counter-checks:
  later draws without alpha test (PsDebug 0x920000): card gaps 188 -> 76
  px; with depth ALWAYS (0x520000): no change; level 0 only (0x1000000):
  no change. The alpha evaluator with the captured texels and stage
  states: D3D's alpha keeps 0 of 149 fragments at the gap pixels, our
  set-up 0 (sampler state identical: LINEAR/LINEAR/POINT mip, WRAP, all
  levels). d3d8test's 12 new alpha-test scenes (mipmapped DXT1/DXT5,
  LOD 0-3, POINT/LINEAR/NONE mip, FF and ps_1_1) pass. So by the D3D rules
  the lines should appear on any card; the owner's reference frames from
  a Radeon X800 (native ps 1.4 path) decide whether real hardware departs
  from that (and where to look next) or shows them as well.
- 2026-11-09, **APS water: the 1-pixel gaps near the horizon, analysis
  and a capture** (on Linux, from the code, the frame dumps of the day's
  PsDebug runs and the draw trace `~/nvlegacy-traces/2026-11-09-aps-drawtrace.log`;
  nothing new run on the card). Not decided yet; the capture below is
  the next step.
  - The gaps are a deterministic function of the scene time: in the runs
    h0, h1000, h2000 the same runs at the same pixels in the same samples
    (26-35 of 60; e.g. s029a 307:465+28 307:587+10 310:346+3 311:406+15
    315:45+5 334:994+3 in all three), the runs h800 and h80000 the same
    features a few pixels on (their samples fell a little later), both
    buffers of a pair alike. Rows 306-311, 315-316 and 334, 8 to 36 rows
    under the water's far edge (row 298), moving sideways with the camera.
    So no race and no timing: geometry or rasterisation of this draw.
  - The water's vs 1.1 (298 tokens, 210 NV50 instructions): 2D value
    noise from a table in c32..c95 (`mov a0.x` of `frac(x * c8.x) *
    c8.y`, the weights from `expp`'s y, smoothstep `(c9.w - c9.z t) t t`),
    oPos = m4x4 c0 of v0 with y + noise * c10.w. Our compile floors a0
    (`cvt rmi s32`, `shl $a1 4`, as Wine and native D3D do for vs 1.x),
    expp.y is `x - floor(x)` exactly, dp4 is mul + 3 mad. tools/gapcheck
    on a synthetic grid with this shader and made-up constants: on-screen
    positions within 0.001 px of an evaluation of the tokens in IEEE
    single (7 of 2441 vertices on another 1/256-px point), 0.003 px of one
    in double: nothing in the compile moves a vertex by a pixel.
  - Indices (dp2.c draw8, draw.c draw_elements): the range scan, the
    copy of [lo, hi] and index - lo in VB_ELEMENT_U16 pairs (an odd first
    one through U32, packets of 2047 words, pb_space never splits one) are
    Mesa's nv50_draw_elements_inline_u16; one index stream between
    VERTEX_BEGIN_GL and VERTEX_END_GL, no split of the draw, nothing at
    65535, a draw over 4 MB of vertices refused (the water: 121 KB, VB 59
    of 4339 vertices, IB 60 of 25662 indices if those are its buffers).
  - Rasteriser state against Mesa's nv50: VIEW_VOLUME_CLIP_CTRL is
    0x1080, the value of Mesa's branch without NV50_SCISSORS_CLIPPING,
    which Mesa defines (it writes 0, and 0x1018-like values for no depth
    clip); rnndb (gf100_3d.xml): 0x0000 culls whole triangles only,
    0x1000 with 0x80 clips properly. The PsDebug 0x800 run (0x1018) kept
    the gaps, so geometric clipping is not it. Pixel centres (translate
    + 0.5, PIXEL_CENTER_INTEGER 0), SCREEN_Y_CONTROL, front face, polygon
    mode, multisample, zcull off: as they should be; Wine's d3d8 does the
    same half pixel (plus a measured fill-convention offset, which only
    moves ties).
  - Ranked: (1) the geometry as drawn is not watertight near the water's
    far edge (T-junctions, seams, open edges of the lake mesh, or rows of
    sub-pixel slivers) and our vertex positions differ from what the
    owner's NVIDIA/ATI runs drew there; (2) the card loses pixels of
    geometry without gaps, with some state of ours (then the model below
    covers the card's gaps); (3) indices or vertices delivered wrong
    (statically clean, rechecked by the tool on the real data); (4) the
    vertex program (statically clean, rechecked). Pixel-stage causes are
    out: no texkill, the c0 output (PsDebug 8) and depth ALWAYS keep the
    gaps, and the magenta clear (0x20000) shows that no draw covers them.
  - **The capture** (hal32/README.md "PsDebug 0x100000"): every input of
    the water draw once, then per frame what changes, and at each Flip
    the runs of the clear colour the picture kept; tools/gapcheck runs
    the vertices through the tokens (single, double) and through our
    program in the simulator, checks the pushed index words, the mesh's
    open edges and T-junctions, and a coverage model (D3D viewport and
    top-left rule at 1/256 px) against the card's runs. **To run in the
    VM**: PsDebug `dword:00120000`, 3DMark2001 SE's Advanced Pixel Shader
    test alone, keep the debugcon log; `build/gapcheck LOG`. The card's
    runs that the model leaves uncovered too: geometry; those the model
    covers: the hardware or its state.
  - 2026-11-09 evening, **the capture with the later draws**
    (`~/nvlegacy-traces/2026-11-09-aps-capture/capture-later-120000.log`,
    PsDebug 0x120000; on Linux with gapcheck): no gap pixel recorded, for
    two reasons. (a) The first record logged the water's data, the 19
    blocks of the later draws and 556 clear lines, about 1 MB at the
    log's ~55 KB/s: the next record came 10.8 s after the first water
    frame, while the first capture's gaps were at 7.4-10 s (its records
    3-8, after a 7 s stall of its own); 3DMark2001 runs on the clock, and
    a cut through black at about 10.8 s starts another shot. The flips
    were scanned (12 `cap holes`, 0 runs). (b) Records 1-5 lie in a fade:
    later draw 14 is a full-screen XYZRHW quad blended DESTCOLOR, ZERO with
    diffuse ff000000, ff000000, ff333333, ff787878, ffeeeeee (00ffffff,
    alpha-tested away, from record 6 on; ffd3d3d3 in record 12), so a gap
    is magenta times a grey, (g, 0, g), which the exact-colour scan does
    not see. The model with that quad not counted as covering: in records
    1, 2 and 6-12 an opaque later draw covers every pixel of the water's
    own cracks (e.g. later draw 4 at depth 0.9956 over the water's 0.9970);
    in record 3 four crack pixels, 707-710 on row 310, keep the clear
    colour (later draw 1, a background object at depth 0.9991, misses them
    by 0.21 px). Coarser snapping does not close the cracks: of the first
    capture's 19 gap runs the model leaves 19 uncovered at 1/256 px, 17 at
    1/64 and 14 at 1/16 (`gapcheck --snap 6 / 4`).
  - **The capture changed accordingly** (hal32/README.md): the indices and
    vertices are copied when first seen and logged at ContextDestroy
    (registry CapDataMs: that many ms after the first record instead),
    nothing large is logged while the test runs; a later draw's block is
    named by its sums; one clear line per record and target; the scan
    also counts magenta times a grey. gapcheck finds a record's data by
    its sums, in the log or in `--data` logs, and does not count a
    blended draw as covering. Checked on Linux: the self-test (the older
    format, today's with the data flushed at the end, and a session whose
    data is in another one); the real capture converted to today's format
    (data at the end, blocks by name, one clear line, frame records by
    sums) analysed identically to the original, also without its data
    and with `--data` on the original; capture-120000.log analysed
    identically by the old and the new gapcheck.
  - 2026-11-09 night, **the third capture: the alpha test**
    (`capture-v3.log` 0x120000, `capture-v3-920000.log` without the
    later draws' alpha test, `capture-v3-520000.log` with their depth test
    ALWAYS; the owner's runs, gapcheck on Linux). 28 records, gaps in 7
    (records 11-18, 188 px in 40 runs, all also open in the water-only
    model). The later draws cover 113 of those pixels in the model: later
    draws 9, 10, 11 (130, 152, 76 triangles, vs serial 4 `m4x4 oPos, v0,
    c0` / `mov oT0.xy, v1`, ps serial 5, 7 tokens: `tex t0`, `mov r0, t0`;
    ALPHATESTENABLE, ALPHAFUNC GREATEREQUAL, ALPHAREF 0x80; draw 12, 0x6b,
    draws nothing there), at depth 0.9971-0.9972, in front of the water
    (0.9975). Without their alpha test the card's gaps fall to 76 px; with depth
    ALWAYS they stay (189 px): our alpha test rejects them there. Their
    texture coordinates there (gapcheck, the vertex shader in the
    simulator): v 0.18-0.21 near the top of the texture, u 0.2-0.5,
    0.021 x 0.011 of the texture per pixel: sprites of about 50 x 90 px
    (rows 292-383), so a 128-texel texture is minified 2.7 times (LOD
    1.4). Which texture they sample is not in that log: the HAL's texture
    lines stop at its log budget (textures 20-26 of the session not
    logged); the session's only video-memory textures are eight
    single-level DXT5 (handles 28-35, copies of single-level system ones),
    while its 128x128 DXT textures with full chains (handles 109, 119, 129,
    each after a vertex and index buffer of the sizes of later draws 12,
    11, 10) live in system memory only, where no record of ours is.
    Statically: ALPHA_TEST_REF ref/255 and GEQUAL mapped as Mesa does, the
    sampler and TIC set up as Mesa does, DX8 filter numbers checked by
    d3d8test (mip filters NONE / POINT / LINEAR), TEXBLT marks the
    destination for upload. So the capture now logs, for every
    alpha-tested later draw, its pixel shader, constants, the texture of
    each stage it samples (levels taken against DirectDraw's chain and
    where that stopped, or a stage without a texture), the TIC/TSC words
    and the stage states as sent, with each texture's whole chain; and
    gapcheck evaluates the alpha at the gap pixels both as D3D defines it
    and as our TIC/TSC set it up (self-test: a minified DXT5 chain whose
    level 0 passes and whose smaller levels fail, stage states mip NONE,
    TSC mip LINEAR: D3D keeps, ours rejects). New d3d8test scenes check
    the alpha test on mipmapped DXT1 and DXT5 at LOD 0-3 (mip filters
    POINT, LINEAR, NONE; fixed function and ps_1_1 `tex`/`mov`). New
    experiment bit PsDebug 0x1000000: the later draws sample level 0 only.
- 2026-11-09, **DDHELP crash in nv50hal.dll fixed** (a latent bug, not
  from the CPU-time changes): after 3DMark2000 exited, DDHELP faulted in
  `clear_entry` (d3d/context.c) at `mov esi,[ebx+1f0h]`, reading
  `c->pid` of a surface copy at 006a5e70, an address in 3DMark2000's
  private heap. The handle table is in the DLL's shared section and other
  processes (DDHELP cleaning up) call in, so every read of a copy now
  checks the owner first (`handles[i].pid`, `copy_here`); the parent's
  attach list, the lookup's "ours" test and d3d_surface_destroyed's record
  compare were exposed the same way. Mapped with an unstripped build of
  the same sources (objdump: _clear_entry+0x85). 3DMark2000 default
  benchmark again (20318) and exit: no fault.
- 2026-11-09, **HAL CPU-time changes (PerfOff bits 0x01-0x40) in the VM**:
  d3d8test 0, d3dtest 0, ddtest 0 with all on. 3DMark2001 SE, vsync off,
  Profile on, against the same conditions before the changes: **17496 ->
  19784 (+13 %)**; High Polygon Count 1 light 73.2 -> 134.2 MTriangles/s,
  Vertex Shader 206.7 -> 292.4 fps, game tests +8 to +15 % (Car Chase low
  220 -> 252 fps, HAL CPU 2.54 -> 1.88 ms/frame; Lobby low 241 -> 266,
  2.03 -> 1.52 ms; Nature 117 -> 129). Per frame in Car Chase low: lookup
  319 -> 53 us, constants 439 -> 319, indices 233 -> 125, log 123 -> 87;
  vertex copies stay 0.4-2.5 ms (DX8 vertex buffers live in the runtime's
  system memory and the HAL sees no Lock: the D3DBuffer callbacks are the
  next lever). APS water with the changes: no flashing blocks (the
  detector's 4 hits are static scene detail, identical in both buffers).
  Logs: ~/nvlegacy-traces/2026-11-09-3dmark-profile{,-perf}.log.
  3DMark2000 default benchmark with the changes (vsync off): 20063, every
  scene rendered (DX7 path incl. the indexed-token packets, PerfOff 0x04).
- 2026-11-09, **the clocks: the card runs at the VBIOS's boot clocks,
  not its 3D level** (`nv50tool clocks`, card on vfio-pci after VM
  sessions, VM off; read only: core/clk.c is nouveau's nv50_clk_read for
  0x92, the levels bios/perf.c's nvbios_perfEp; test_clk checks the
  decode of these registers worked by hand). Crystal 27 MHz (strap
  9f42949a); reference PLL e81c 00032001 = 108 MHz; c040 2c801c33;
  nvpll 4028 80010000/00002505, spll 4020 80010000/00001e02, mpll 4008
  90596400/00002505: **core 399.6, shader 810.0, memory 399.6 MHz** (vdec
  199.8, host 277.78, dom6 416.67). The VBIOS (62.92.89.00.07, MSI)
  performance table, version 0x35, has two levels: pstate 03 core 300 /
  shader 600 / memory 100 MHz (voltage id 5f), and pstate 0f **760 / 1836
  / 1150 MHz** (voltage id 78), the 3D level NVIDIA's driver selects
  (reference GTS 250: 738/1836/1100). So under our driver the GPU runs at
  53 % of its 3D core clock, 44 % of the shader clock and 35 % of the
  memory clock; nothing in nvlegacy reclocks (nouveau does not reclock a
  G92 either: g84_clk_new allows it from 0x94). Consistent with
  3DMark2001's fill rate of about 2.9-3.0 GTexels/s single and multi
  alike (memory-bound: a 256-bit bus at 400 MHz GDDR3 is 25.6 GB/s).
  Reclocking is a separate decision (owner); the HAL's profile summary
  prints the clocks (CLOCKS_GET).
- 2026-11-09, **SSE2 HAL, measured** (VM `-cpu pentium3,+sse2`, API 9):
  xmmtest ok (XMM and MXCSR survive task switches). 3DMark2001 SE with
  vsync at "application" scores 6589 (x87) because every game test runs
  at the 60 Hz refresh: useless for driver comparisons. With `nvset vsync
  off` (frame limit 1/1): **x87 17697, SSE2 17914 (+1.2 %)**; per test
  0-1.5 %, most in the CPU-bound low-detail games (Dragothic low 262.7 ->
  266.0, Lobby low 267.8 -> 271.0 fps); fill rate, polygon throughput and
  the shader tests unchanged (GPU-bound). d3d8test 0, d3dtest 0, ddtest 0
  with the SSE2 HAL; with `-cpu pentium3` the HAL refuses to load
  ("this CPU has no SSE2"), Windows and the native desktop run, DirectDraw
  unaccelerated (ddtest 73 failures, expected). Note for test runs: the
  Run dialog completes a typed command from its history; send Delete
  before Enter.
- 2026-11-08, **display policy: the owner's check of port 2** (EIZO
  EV2436W, an LCD on VGA): `native-set --primary 2 --src 1024x768
  --refresh 60`: colour bars, the monitor reports 1024x768 at 60 Hz. (A
  first 75 Hz run was not judged: the 300 s hold had ended before the
  owner looked.) `native-set --primary 1 --secondary on --identify`: "1"
  on the capture card (head 0, 1080p), "2" on the EIZO (head 1, 1024x768
  at 75 Hz): clone on two display controllers works. To change: the
  secondary got 75 Hz (the highest inside the EDID range); an analog LCD
  wants 60 (owner): the secondary's default refresh should be the EDID
  preferred timing's rate.
- 2026-11-08, **APS water blocks: cause confirmed on the card**. With
  texture register blocks aligned to 4 (ra.c, as Mesa; water at $r4 $r12
  $r8 $r16 $r20) 3DMark2001 APS shows 0 blocks of >= 2 quads in 110 1:1
  frames; with `PsDebug 0x10` (the old placement, $r1 $r11 $r7 $r15 $r19,
  identical code otherwise) 18 blocks in 15 of 110 frames, as before the
  fix (16-22). So a texture result block that crosses an aligned
  4-register group is read early when another fetch in flight writes into
  that group: the scoreboard waits per aligned group. PsDebug back to 0.
- 2026-11-08, **APS water: a half-warp at a time; texture register
  blocks across register groups (inferred), now on a multiple of 4**
  (analysis on Linux of the frames and the program; nothing run on the
  card or in the VM yet).
  - The unit is a half-warp. Merging the quad-pure dark islands that
    quaddet.py accepts (bright ring around each) when they lie within
    20 px of each other, the three runs of the afternoon (scratch
    aps3-aps5, 351 frames) give 43 clusters of exactly 4 quads, 2 of 3,
    7 of 2, 60 single quads (mostly scene specks that are in both buffers
    of a sample), and none of 5 to 8. The four quads are laid out as the
    rasteriser filled the half-warp: 4x4, 8x2, two 2x4 side by side, an
    L of three quads with the fourth 12 px away. The blocks of the two
    buffers of a sample are mostly at unrelated places (one pair on the
    same row 20 px apart): a timing effect, likelier where the fetches
    miss the cache, not a fixed function of the pixel's data.
  - The program as the HAL compiled it (envydis): five fetches into the
    blocks $r1-$r2 (bump), $r11-$r14 (reflection), $r7-$r10
    (refraction), $r15-$r18 (r3), $r19-$r22 (r4). The last four are in
    flight together, and each runs from one aligned group of four
    registers into the next, the group the next fetch starts in: the
    refraction's .yzw in the reflection's $r8-$r11, the reflection's in
    r3's $r12-$r15, r3's in r4's $r16-$r19. Nature's ps 1.1 water (bump in
    $r0-$r2, cube in $r5-$r7) has no group shared by two fetches in
    flight, and is clean. (From the log: the first water draw binds the
    same 1024x512 render target, handle 165, to stages 1 and 2, and its
    vertex shader writes oT2 = c17: the refraction is read at the bumped
    reflection coordinates plus a constant offset, i.e. probably the
    other half of one target; oT3 = the view vector's y, oT4 = v2.)
  - Why the group would matter: the rule of 2026-11-03 ("only a read of
    the first register waits") rests on random program 2217, whose block
    was $r7-$r10, across two groups; there a read of $r8 did not wait and
    one of $r7 did. `assume texraw` read .z and .w right after its fetch
    into $r4-$r7 (aligned) and never saw a stale value (five variants
    reading .z or .w first, 8 to 16 runs each in four configurations),
    which the first-register rule explains only by "too short a
    program". Both fit "a read waits for a fetch through the aligned
    group of four that holds its first register". On that reading a
    fetch whose results land in the group
    another fetch waits through can release that wait early, and a
    half-warp whose own results come late (a cache miss) reads the old
    registers (its coordinates, leftovers). At `mul $r0 $r15 $r19`, right
    after r3 lands in r4's group, that is a wrong lrp weight: the lrp
    extrapolates toward the lake bed (brown) or below 0 (black). Mesa
    never builds such code: its allocator aligns every vector of 3-4
    registers to 4 and of 2 to 2 (nv50_ir_util.cpp BitSet::findFreeRange;
    nv50 GPRs counted in half registers), so a texture result never
    crosses a group and two fetches never share one.
  - Change: ra.c places every texture block (width 4) on a multiple of 4
    (the water: $r4 $r12 $r8 $r16 $r20, 24 registers instead of 23); the
    simulator rejects a block that is not (make test: the 3000 random
    programs, 179 fixtures and the fixed-function suite all pass with
    the check); the key listings ps_tex_modulate and ps_bem_depth only
    renumber (envydis round trip clean). PsDebug (hal32/README.md) puts
    the old placement back (0x10, the same words as before, checked by
    shader/tests/test_aps.c) and shows intermediates.
  - Ranked low, from the code: the sampler state of stages 1 and 2 (D3D
    CLAMP is already CLAMP_TO_EDGE in texture.c wrap(), BORDER takes
    D3DTSS_BORDERCOLOR, every texture of the scene has one level and the
    TIC says so; a sampler setting acts on the same pixels every frame);
    NaN or inf from t1.w or bem (t1.w is the mirrored camera's w, > 0 on
    and next to the water; bem of a [-1, 1] bump is finite; a NaN LOD
    would hit the same quads in consecutive frames); the Q8W8V8U8 SNORM
    decode and BUMPENVMAT (systematic, not a flicker); the ps 1.4 [-8, 8]
    clamps and phase handling (deterministic, IR and listing read); a race
    between draws (flush before every draw, above).
  - **To run in the VM** (owner; APS with 1:1 dumps of both buffers as
    before, quaddet.py over 110 frames; `HKLM\Software\nvlegacy\nv50`
    DWORD `PsDebug`, set before starting 3DMark; the HAL log names the
    value and `texture blocks at ...` of the water):
    1. PsDebug 0 (the new build): expected 0 blocks (16-22 per 110 frames
       before).
    2. PsDebug 0x10 (the old placement, same build): expected the blocks
       back. 0 in run 1 and about 16 or more here settles the cause; then
       nothing else is needed.
    3. 0x30 (old placement, wait after every fetch: never two fetches in
       flight): expected 0. Blocks here would mean a single fetch can be
       read early, not only through a shared group.
    4. Which value goes wrong, all with the old placement: 0x13 (r3 * r4,
       the lrp weight) and 0x16 (the lrp before c0) are expected to show
       the blocks; 0x11, 0x12, 0x17 (r1, r2, r4 as they end), 0x14 (the
       bumped coordinates), 0x15 (the bump fetch; this mode moves the
       later blocks) and 0x18 (c0, one flat colour) clean. Blocks in 0x18
       would mean the constant buffer races after all; blocks in 0x14 or
       0x15 that the bump or bem goes wrong first.
    5. Only if run 1 shows blocks: 0x40 (texlod 0: no derivatives), 0x100
       (point sampling, LOD 0, no anisotropy), 0x200 (clamp to edge), and
       the output modes 1-8 without 0x10, to find what else.
- 2026-11-08, **driver tab T2/T5 in the VM**: `regedit /s NV50CPL.REG`,
  Display Properties > Settings > Advanced shows the "GeForce" tab after
  Color Management (Display: scaling/output, all four outputs offered with
  both screens attached; D3D/DDraw: vsync, frame limit "the display runs
  at 60 Hz"; Fan greyed; About: API 8, NV92, 1024 MB, native 1024x768x32
  on 1920x1080). Apply with scaling Full: `settings: SET gen 1 ... written
  to HKLM\Software\nvlegacy\nv50 (6 values, flushed)`, the escape re-sets
  the mode live (picture 1920x1080); Output Both: live clone (`outputs
  3`). After a restart the VxD reads `scale 2 (registry)`, `output 3
  (registry)` and boots that way. `nvset reset` back to the defaults
  (live). The DLL unloads cleanly (objects 0, pages 0).
- 2026-11-08, **APS water blocks after the constant-buffer change: still
  there** (owner, 10 frames marked in frames-1to1-after-fix). Blocks are
  dark brown to black, uniform, quad-pure (4x4, 6x4 staircases, 8x2,
  2x4) with even-aligned edges; their colour is not one foreign c0 any
  more (block/surroundings ratios vary per block: 0.62/0.25/0.07,
  0.29/0.09/0.05, 0.57/0.30/0.15 ...): consistent with the reflection
  fetch (r1) of a whole quad returning ~0, leaving the dark refraction
  (lake bed), or both fetches ~0 (black). A detector for quad-pure dark
  islands (scratch quaddet.py; finds 8 of the owner's 11 marks, few false
  hits) counted blocks of >= 2 quads in 110 frames: before the CB change
  22 (18 frames), after 20 (20), with the texture cache now invalidated
  after every GPU write (render-target switch, Blt, TEXBLT; Mesa's
  GPU_WRITING rule, kept) 18 (16), and with an experiment flushing the
  texture cache and GRAPH_SERIALIZE before every draw 16 (13 of 105). So
  no race between draws: the fault is deterministic inside the water draw
  (data-dependent, per quad). Candidates for the next session: the
  sampler state of stages 1/2 (address mode: D3D CLAMP mapped to NV50
  CLAMP (GL_CLAMP, border blend) instead of CLAMP_TO_EDGE would give a
  black border colour; anisotropic footprint), the signed Q8W8V8U8 bump
  read feeding bem, the dependent texld's coordinates for helper pixels.
- 2026-11-08, **driver tab T0/T3 in the VM (API 8)**: the VxD logs
  `settings: the defaults (...); no registry yet`; `nvset vsync off fps 2`
  -> `SET gen 1 ... (changed 6, clamped 0)`, `nvset fps 9` -> divider 4
  `(clamped 4)`, `nvset reset` -> gen 3 defaults. ddtest 0 failures (its
  `vsync` part: DirectDraw flips under every vsync/limit/flag case at the
  expected rates), d3dtest 0, d3d8test 0 after the next point. **Win98
  SE's DX8.1 runtime reports PresentationIntervals 00000001 (ONE only)**
  although the HAL reports IMMEDIATE|ONE..FOUR in D3DCAPS8 and
  DDCAPS2_FLIPNOVSYNC|FLIPINTERVAL in the one DDHALINFO both DirectDraw
  and D3D8 get; a DX8 game therefore always presents at ONE. The
  driver-forced settings work under DX8: vsync off 4409 presents a
  second, frame limit 1/2 29.9, vsync off + 1/4 14.9 at 60 Hz. d3d8test
  now measures only the intervals the runtime offers (the rest logged as
  skipped). The constant-buffer race scene (ps_race) passes with the old
  and the new HAL, so it does not reproduce the APS blocks; 1:1 APS frames
  with the fix for the owner: ~/nvlegacy-traces/2026-11-08-aps/
  frames-1to1-after-fix/ (dump base corrected to BAR1 + 1 MiB).
- 2026-11-08, **3DMark2001 SE Advanced Pixel Shader: the flashing blocks
  on the water are the next draw's c0 reaching the water draw; the HAL
  re-defined and re-bound the constant buffer before every upload.**
  Symptom (owner, 1:1 dumps of both flip buffers, about 20 % of frames):
  groups of 2x2 quads of at most 32 pixels (one warp: staircases along the
  water triangles' edges) of a nearly uniform wrong colour, on the water
  only; the Nature test (ps_1_1 water) is clean.
  - Evidence from the frames (the 19 blocks the owner circled,
    `~/nvlegacy-traces/2026-11-08-aps/frames-1to1`, pixel values read out
    of the PNGs): in every block the colour is the neighbouring frame's
    correct colour times one per-channel factor, constant across the
    block: (0.62, 0.34, 0.19) in s028a, (0.53, 0.32, 0.22) s016b, (0.50,
    0.26, 0.18) s022a, (0.46, 0.25, 0.13) s008b, (0.60, 0.30, 0.19) s015a
    (the same brown factor five times), 0 in s022b (black), 0.35 s010b,
    1.14 s026a, 2.4 s016a, (6.3, 4.8, 3.3) s015b. The water's ps_1_4
    (tokens at line 1841 of the HAL log `debugcon-aps-run.log`; 87 NV50
    instructions, five texture fetches, two of them dependent) ends in
    `mul r0, r0, c0`, the `ld c0[]` being the last thing the program does,
    so a factor on the finished colour that is uniform per warp (a
    constant load is per warp) is c0 holding another draw's value: the
    draws after the water upload their own fragment constants (FF
    TEXTUREFACTOR, their c0) into the same buffer. Nothing else in the
    frame is per warp and timing dependent: every texture of the scene has
    one mip level (HAL log: DXT5, the 1024x512 render target, the
    Q8W8V8U8 bump map), the TIC/TSC say so (no LOD can pick a wrong
    level), and the compiled program (envydis listing) has no
    texture-result hazard under the measured rule (entry of 2026-11-03).
  - Cause, in the code and against Mesa: `hal32/d3d/draw.c upload_cb`
    emitted `CB_DEF_ADDRESS_HIGH/LOW`, `CB_DEF_SET` and `SET_PROGRAM_CB`
    before every `CB_ADDR` / `CB_DATA` upload, i.e. after nearly every
    draw (any render-state change marks both constant sets dirty). Mesa
    defines its uniform buffers once (`nv50_screen_init_hwctx`,
    screen.c:522-545), binds a stage's buffer once
    (`nv50_constbufs_validate`, shader_state.c:69-73) and pushes only
    `CB_ADDR` / `CB_DATA` between draws; GL applications update uniforms
    between back-to-back draws through that path with no serialisation,
    so `CB_DATA` on its own is ordered against the draw before it, and the
    re-definition / re-binding in front of it is the one thing our
    sequence had that Mesa's does not. Nature's water reads its constants
    at the start of a short program; the APS water reads c0 after five
    fetches, the window the next draw's upload fell into.
  - Fix: `g3d_init` defines and binds the HAL's four constant buffers
    once (g3d.h `G3D_CB_*`: vertex c0..c255 4 KB, fragment 256 B, two aux
    buffers of 512 B); uploads are `CB_ADDR` / `CB_DATA` only; the vertex
    user buffer's zero padding covers what the previous upload wrote
    (`cb_words`), so reads past a program's constants still return 0 as
    the backend contract says (backend README section 1). Tests:
    `pushbuf/tests/test_g3d_cb.c` (the init sequence; an upload emits no
    definition and no binding) and d3d8test "ps_1_4: 128 draws, c0 set
    before each" (the water's kind of shader over a 4x4 grid of quads with
    alternating c0, drawn 8 times; a block of the other quad's colour is
    the race). **To confirm in the VM**: d3d8test's scene with 0 pixels
    wrong over several runs, then 3DMark2001's Advanced Pixel Shader
    without blocks (owner, frame dumps as on 2026-11-08). If blocks
    remain, `CB_DATA` itself races on this card: fall back to a ring of
    constant slots bound per upload (Mesa's UBO path, with
    `CODE_CB_FLUSH`) or `GRAPH_SERIALIZE` before an upload.
  - Apart from this bug: the 1-pixel lines at the horizon are in both flip
    buffers of a dumped pair (so not single-frame), colour 0x323296
    whatever is around them, on the far slivers of the water mesh only:
    consistent with the stage's border colour or edge texel where the
    perturbed reflection coordinates leave the texture; look again after
    the fix.
- 2026-11-08, **driver tab T1: where Win98 SE loads a display tab**
  (tools/win98/tabprobe, three CLSIDs registered at once, debugcon log
  kept in the session; Display Properties opened with `control
  desk.cpl`, hosted by RUNDLL32.EXE):
  - B (`HKLM\...\Controls Folder\Display\shellex\PropertySheetHandlers`)
    loads when Display Properties opens and adds its tab to the **main**
    sheet (next to Web/Settings); Initialize gets hkeyProgID = HKLM,
    pdtobj NULL. Microsoft's "PlusPack CPL Extension" and "DeskHtmlExt"
    are registered there.
  - A (`HKLM\System\CurrentControlSet\Services\Class\Display\0002\
    shellex\PropertySheetHandlers`, our adapter's class key) and C
    (`...\Controls Folder\Device\...`, where "ICM Monitor Management"
    lives) both load on Settings > Advanced and add their tabs to "NVIDIA
    GeForce GTS 250 (nvlegacy) Properties" (General, Adapter, Monitor,
    Performance, Color Management, then C, then A). Initialize gets
    hkeyProgID = HKLM (not the class key) and a data object with
    "Display Device" (`\\.\Display1`, UTF-16), "Display Name" (the
    DriverDesc) and "Monitor Device".
  - Removal with `regedit /s` of a REGEDIT4 file with `[-key]` lines
    works on Win98 SE's regedit; the DLL unloads cleanly (objects 0,
    pages 0 at PROCESS_DETACH).
  - Decision for T5: register under the adapter's class key (A: the INF
    writes `HKR,"shellex\PropertySheetHandlers\nvlegacy",,,"{CLSID}"`),
    so the tab exists only for our adapter and leaves with the driver.
- 2026-11-08, **M5 on the owner's monitor** (EIZO EV2436W through a
  DVI-I-to-VGA adapter on connector 1 = DCB 2, DAC2; the owner watched,
  the capture card on connector 0 at the same time):
  - nouveau bound first as the reference: it drives DAC2 from head 1 at
    1920x1200 and the monitor syncs (uninitialised VRAM on it); dump
    `ref/dumps/2026-11-08-nouveau-dac-clone.txt` (+ .raw). Our DAC-alone
    state at the same timing matches it in the DAC block (0x61b000-6c,
    except 0x61b064, apparently a measurement) and in VPLL/clock
    registers (0x614104/108 = nouveau's head-1 0x614904/908; 0x615280
    differs only in bit 14/15, which follows the owning head).
  - Head register 0x61630c (undocumented in rnndb) reads 50000000 with a
    SOR only (ours and nouveau's) and 41020000 whenever a DAC is on the
    head, clone included: a status that follows the attached OR, not a
    fault.
  - `disp-set --out 1,2` clone 1080p60 (148.5 MHz) and the API path
    `native-set --outputs clone --src 1024x768` (pillarboxed): the same
    picture on the monitor and the capture card. DAC alone at the EDID
    1920x1200 (193.25 MHz, sync -+) and at DMT 1024x768 (65 MHz, sync --,
    VPLL N1 34 M1 2 N2 17 M2 15 P 3): colour bars, four times in a row,
    also after `native-set --release fini` + `disp-probe` (load detect on
    DAC2, 0x61b004 then reads 10550000) as in the first run.
  - The very first DAC-alone run (1024x768, right after the monitor was
    plugged in, after disp-probe) showed no signal and could not be
    reproduced; most likely the monitor (input scan / deep standby after
    plugging). Unexplained; watch for it on bare metal.
  - Windows 98 with SYSTEM.INI [display] Outputs=3 (set with the new
    tools/win98/iniset): `ioctl: MODE_SET ... outputs 3`, the desktop
    1024x768 pillarboxed on both screens with the hardware cursor (owner).
    Dink Smallwood 640x480x8 in clone: the palette colours right on the
    monitor too (owner). Outputs=2: the monitor alone at its 1920x1200,
    the desktop 1600x1200 centred (owner), the capture card dark. Key
    removed again afterwards (default AUTO = TMDS while the capture card
    gives an EDID).
- 2026-11-08, **hardware cursor in the VM** (M8, API 6): boot logs
  `disp: cursor channel up: 0x610270 = 00010005 (was 00000004)`, every
  USER shape (arrow, I-beam, hourglass) `-> hardware (xor, 64 x 64)`, 0
  software fallbacks. Verified by capture against a memsave of the
  framebuffer: the arrow is on the screen and not in VRAM; the I-beam
  over Notepad text inverts the black letters while text is typed under
  it, and the framebuffer has no hole afterwards; a window dragged by its
  title bar and a desktop selection rectangle leave no traces; accel log
  "0 waited for the cursor", hwcur "0 waited for FREE, 0 lost" after 935
  moves. d3d8test 195/0, d3dtest 0, ddtest 0 (the cursor is back after
  each of their mode sets), Dink Smallwood 640x480x8 (the game's own
  pointer, the hardware one hidden) and back, shutdown: `cursor channel
  deactivated ... 0 error(s)` before the quiet release, VM off. The first
  run failed every HAL device: nv50hal.dll was still the API 5 build
  (hal32/Makefile did not depend on core/include/nv50core/*.h; fixed).
- 2026-11-08, **modesetting M5: the DAC and clone mode on the card**
  (branch commits `disp: M5:`; `nv50tool disp-probe`, `disp-set --out
  N[,M]`, `native-set --outputs`; logs and captures in
  `~/nvlegacy-traces/2026-11-08-m5-dac/`). The owner's analog monitor
  (EIZO EV2436W, through the DVI-I-to-VGA adapter) on connector 1, the
  MS2130 capture card on connector 0. What the card showed:
  - **The monitor answers DDC and sends an EDID on I2C 1** (port 0xe150):
    address 0x50 acknowledged, a 128-byte EDID 1.3, "ENC" 2386 "EV2436W",
    no extension, preferred 1920x1200 @ 193.25 MHz (total 2592x1245, sync
    -+, 59.88 Hz). The 2026-11-01 note ("answers DDC but sends no EDID",
    under nouveau) was for the same monitor on connector DVI-I-1; on
    connector 1 with our bit-bang it reads on the first try. Our I2C layer
    now names the failing step (address NACK / data NACK / clock stuck).
  - **DAC load detection sees the monitor.** nouveau's `nv50_dac_sense`
    (`nv50_dac_sense` in core/disp/disp.c) with the VBIOS's BIT A test
    value, **497** on this ROM (`nv50_bios_dactestval`; nouveau's default
    is 340): DAC2 (DCB 2, OR mask 4, connector 1) reads 0x61b00c =
    b81001f1 after the ~10 ms test: bit 31 done, bits 29:27 = 7, a load
    on R, G and B; DAC1 (DCB 0, connector 0, the capture card's DVI-I)
    reads 801001f1: done, no load. With nothing on connector 1 (the probe
    before the owner plugged the monitor in) DAC2 read 801001f1 too. The
    test works without the engine initialised (run from `disp-probe`) and
    with it (`disp-set --load-detect`); the DAC's "not attached" power
    state is left all-off afterwards (0x61b004 = 10550000, what nouveau
    leaves too). So the 2026-11-01 "nouveau's DAC load detection does not
    see it" does not hold for this connector; the DAC is never made to
    depend on it anyway (`Outputs=2`/`3` force it).
  - **Clone: one head, two ORs.** `nv50_disp_set_mode` with the DCB mask
    {1, 2}: DAC_SET_CONTROL(2) = 1 (OWNER HEAD0, RGB_CRT) +
    DAC_SET_POLARITY(2) = 0, SOR_SET_CONTROL(0) = 0x101, one UPDATE: the
    three supervisor stages run (stage 2.2 runs the OnInt2 script of each
    OR: dcb 2's 0x11bb, 1 opcode 0 writes, and dcb 1's 0xb661, 31 opcodes
    19 writes; the DAC clock 0x615280 and the SOR clock 0x614300 both
    set; stage 3.0 has no clock-compare entry for either, as before),
    armed state DAC2 owner 1 proto 0 and SOR0 owner 1 proto 1, 0 errors,
    DAC2 power 0x61b004 = 00550000 (normal state all on). The capture
    card shows the 1920x1080 pattern pixel for pixel (`04-set-clone.png`)
    and, through the API path, the 1024x768 pattern pillarboxed 1440x1080
    (`07-native-clone.png`), as without the DAC. nouveau's supervisor
    would have run the DAC's scripts only (its `nv50_disp_super_ior_asy`
    returns the first IOR on the head); ours runs every IOR's
    (`super_ior_next`), which is the divergence that makes the clone work.
  - **DAC alone arms every timing asked**: the monitor's EDID 1920x1200 @
    193250 kHz (head 2592x1245, DAC polarity 1: hsync negative) and DMT
    1024x768@60 (65000 kHz, 1344x806, polarity 3); SOR0 is left detached
    and the capture card shows no signal, as expected. 3 stages, 0
    errors each. **Not verified: what the monitor shows.** The owner's
    visual check is the next step (the command lines are in
    docs/modeset-plan.md M5).
  - Through the API (`nv50tool native-set`, the VxD's sequence): the
    probe lists outputs 3 (TMDS dcb 1 "HJW HD TO USB", DAC dcb 2 "ENC
    EV2436W", load detect positive); `--outputs clone` 1024x768 ->
    1920x1080 on both; `--outputs dac` takes the monitor's 1920x1200 EDID
    timing (picture 1600x1200); `--outputs auto` picks TMDS (its EDID
    answered). MODE_RELEASE fini brings the engine down cleanly each time.
  - Baseline kept: `disp-set --out 1` (TMDS alone) unchanged
    (`03-set-tmds.png`).
- 2026-11-08, **modesetting M8: the hardware cursor on the card** (branch
  commits `disp: M8:`; `core/disp/curs.c`, `nv50tool disp-set --cursor`;
  captures and run logs in `~/nvlegacy-traces/2026-11-08-m8-cursor/`, the
  desktop 1024x768 aspect-scaled onto the MS2130's 1080p, pillarboxed at
  columns 240-1679, scale 1.40625). Everything below read from capshot
  frames with the pixel values sampled.
  - **The cursor PIO channel (chid 7) comes up as nouveau's pioc_init
    says**: 0x610270 reads 0x00000004 before, 0x00010005 after (state 1,
    enabled), FREE (0x647008) reads 4 at every write (685 positions in
    one walk, none waited); deactivated it reads 0x00000004 again. The
    head's cursor methods (0x880/0x884/0x89c, mirror 0x610a58/0x610a9c/
    0x610c68) go with the mode set's UPDATE; no error interrupt in any run.
  - **COMPOSITION_XOR is GDI's AND/XOR cursor model, pixel for pixel**
    (`quad-xor.png`, a 64x64 test image over the yellow bar 0xffff00):
    alpha 0xff white and black show opaque (ffffff, 000000); alpha 0x00
    white shows the screen XOR the colour (0000e8 = blue); alpha 0x80 red
    XORs too (15ff00 = green). So 0x00000000 is transparent, 0x00ffffff
    inverts, 0x00rrggbb is screen ^ colour and 0xffrrggbb opaque: every
    Windows cursor, inverting pixels included (the I-beam over the grey
    ramp: 9e -> 6c, `ibeam-crop.png`; the arrow with an inverting shadow,
    `mixed64-crop.png`), is a hardware cursor. No software fallback for
    any 32x32 shape. ALPHA_BLEND (`quad-alpha.png`) is a straight blend
    (alpha 0 transparent, 0x80 red over yellow = ff7e00);
    PREMULT_ALPHA_BLEND (`quad-premult.png`) XORs an alpha-0 pixel as
    well and blends the rest. rnndb names the three modes and nothing
    else; nouveau uses ALPHA_BLEND only.
  - **A W32_H32 cursor reads 256-byte rows** (`mixed-crop.png`,
    `colour-crop.png`): a packed 32x32 image (128-byte rows) came out
    squashed to half its height (every other row) over the previous run's
    64x64 image, still in that VRAM below the 4 KiB. nouveau never shows a
    32x32 cursor (DRM's cursor size is 64x64). Every image is laid out
    64x64 now, the shape at the top-left, the rest transparent
    (`mixed64-crop.png`: the arrow right).
  - **Composed before the scaler**: the 64x64 cursor at desktop (100,100)
    appears at capture (379,140) as a 91x91 square (`quad-alpha.png`,
    bbox 379..471 / 140..230: 100 * 1.40625 + 240, 64 * 1.40625). Positions
    are desktop pixels in every scaling mode; the cursor is scaled with
    the picture; nothing to map in the driver. **Composed after the LUT**
    (`lut8inv.png`, 8 bpp with the grey ramp inverted: the white bar
    shows black, the cursor's white pixels stay ffffff): the cursor does
    not pass through the palette.
  - **Signed positions and clipping**: the point register takes the
    image's top-left as signed 16-bit (hot spot 0 in CONTROL_CURSOR): the
    arrow at (-6,-6) shows its lower-right part in the corner
    (`topleft6-crop.png`, 10x12 px), the colour arrow at (1010,750) is
    clipped at the picture's bottom edge (`botright-crop.png`); a cursor
    entirely off-screen shows nothing and raises nothing.
  - Not yet run: the VM (nv50.drv's hwcur.c), the DAC (M5) and a 16 bpp
    desktop with a colour cursor. The capture card's chroma processing
    smears single-pixel columns (the I-beam's stem is 2 px, read as grey
    6c instead of 61), so pixel-exact checks of thin features are not
    possible with it.
- 2026-11-08 (late night), **the display registers under the VBIOS's VBE
  desktop: the handover path is live** (read by the main session with
  QEMU `xp` on BAR0 while Windows ran on VBE mode 0118 = 1024x768x32 with
  the capture card driven by the VBIOS through the dongle's EDID; the M7
  code was shaped by it, docs/modeset-plan.md M7 status): 0x610024 =
  0x00000100 (INTR_1 bit 8 set: nouveau's "steal from vbios" branch of
  `nv50_disp_init` will run on the first native init in the VxD),
  0x6194e8 = 0x00000803, 0x610200 = 0x48070008, 0x610010 = 0x00000001,
  0x610030 = 0, 0x610028 = 0, 0x61002c = 0, 0x610b70 = 0x610b74 = 0x101
  (both SORs attached, assembly and armed), head 0 0x610ad0 = 0x02824414
  (148500 kHz), 0x610af8 = 0x04650898 (total 2200x1125: the VBIOS runs
  CEA 1080p and scales 1024x768 itself), 0x61c004 = 0x00000001, 0x61c804
  = 0x10000000. Not yet verified: that the handshake completes (bit 1 of
  0x6194e8 clears) and what state the VBIOS's INT 10h needs back for a
  DOS box (`nv50_native_release`'s policies, SYSTEM.INI `DisplayRelease`).
- 2026-11-08 (night), **modesetting M7 preparation: the review's findings
  fixed on Linux and exercised on the card; the display engine ends the
  session wedged** (`core/disp/`, `nv50tool disp-set --cycles/--keep/
  --fail-init/--skip-super`, branch commits `disp: M7 prep:`;
  docs/modeset-plan.md 4a has the status per finding). What the card
  showed, in order:
  - **`nv50_disp_fini` deactivating the core channel blanks the display.**
    After nouveau's `nv50_disp_core_fini` sequence (0x610200 bits 4 then
    1:0 off) on our running mode, the method mirror reads the placeholder
    state in both copies (HEAD 0 0814 = 00050008 armed and assembly, SOR
    0600 = 0, 0860 = 0) and the capture card shows "no signal". So the
    "channel off, scanout on" state the VBIOS leaves after a VBE set
    (0x48000008 with a picture, M3) is not reached by deactivating a
    channel that owns the heads: the VBIOS drives its picture outside
    EVO. Consequence for M7: the VxD must not fini the engine while the
    desktop is on it; `nv50tool --keep` leaves the channel running at
    exit (the M3-M6 behaviour) so the pattern survives between runs.
  - **The deactivation's state wait (0x001e0000) passed in 32 ms when
    the channel was idle** (0x49000008 both at the takeover of a channel
    left running by the previous run and at a normal fini), and **timed
    out whenever a supervisor request was outstanding** (0xcb0d0008 with
    a stage-2 request stalled, 0x8f0d0008 later): M3's 0x490e0008 was
    that case.
  - **0x610030 has no PENDING indicator for a request** (rnndb names bit
    31 so): it reads 0x2a0 idle and with a stage-1 request stalled alike
    (test hook: the recorded request dropped), 0x2b0 at stages 2 and 3.
    What shows an outstanding request is **0x610200 bit 31** (channel
    busy; the init waits for it to clear): 0xcb0d001b while a request
    waited, 0x2d0b001b with the mode complete. A by-hand ack (poke
    0x610030 = 0x80000000) with the stage-1 request stalled moved the
    engine on: INTR_1 raw 0x20 (stage 2), 0x610030 = 0x2b0. The code's
    recovery (`nv50_disp_super_recover`) uses the busy bit, and only at a
    wait's error exit and in the fini (a channel is also busy, briefly, on
    every UPDATE); on the card it acked the dropped stage-1 request at the
    4 s timeout and stage 2 arrived and ran from the recovery poll.
  - **An ack written while no request is outstanding latches 0x610030
    bit 31** (0x800002b0) and does not clear by itself (writing 0 clears
    it; the next ack latches again). That is rnndb's PENDING: the ack,
    not the request. The code never acks twice (the latched bit is
    checked first).
  - **A stage 2 run with stale state leaves the engine busy for good.**
    With stage 1 dropped by the hook, `nv50_disp_read_state` never ran,
    so stage 2.2 looked up the IED "on" script with link 3 ("missing IEDT
    RS for 01:01") and the SOR was not configured; stage 3 was never
    raised (3 s of polling), 0x610200 stayed 0x8f0d001b, and from there
    nothing recovered it: the deactivation left 0x8f0d0008 busy, a
    re-init timed out on the busy bit (ours and nouveau's: `switch-gpu.sh
    nouveau` gave "disp: core fini: 8f0d0008", "core827d allocation
    failed: -16", probe failed), the ack latched, 0x610030 = 0 then one
    ack did not help. Supervisor stage latency, for the record: stage 1
    arrives within the same millisecond as the UPDATE, stages 2 and 3 a
    few ms apart (the `[+N ms]` in the supervisor log). **The card is
    left in that state (channel 0x8f0d0008, 0x610030 0x800002b0, no
    picture)**; the VBIOS POST (the VM's start, or `nv50tool post
    --force`) is the expected cure, not tried from this session (the
    instruction was to stop after the nouveau cycle). The lesson for the
    code is in: never drop a stage, never ack without a request, and a
    failed mode set's wait exit acks only a request the ISR has not
    recorded (the stage-1 drop is a test hook, not a production path).
  - Also verified today: the init's unwind (`--fail-init 3` was not
    reached on the card before the wedge; the fake-card test covers the
    three steps), the fini order (channel first, interrupts, memory) on
    three finis, `--cycles` not reached on the card. The ctxdma flags0
    0x0019003d are what nouveau builds (dispnv50 asks ACCESS_RDWR,
    usernv50.c sets 0x00080000): the review's finding 8 was mistaken
    about nouveau, the open question (why ACCESSRW USEVM fails for a
    display ctxdma) is in docs/hw/questions.md.
- 2026-11-08 (later), **modesetting M6: scaling and the EDID output
  timing on the card** (`core/disp/edid.c`, `nv50_disp_view_calc`,
  `nv50tool disp-set --src WxH --scale m`, branch commits `disp: M6:`).
  The output timing is the first detailed timing of the EDID read over
  DCB 1's I2C port 0 at mode-set time (the MS2130's CEA 1080p60, read on
  the first try every run, ~40 runs), the source is a VRAM surface of
  any size, VIEWPORT_SIZE_IN = source, VIEWPORT_SIZE_OUT = nouveau's
  `nv50_head_atomic_check_view` result, scaler TAPS_1. Measured with
  `capshot.py` and PIL (columns/rows above luminance 60; the pattern's
  1-pixel white border makes the edges exact):
  - 640x480 aspect: 1440x1080 at columns 240-1679 (240 black a side);
    full: 1920x1080; none: 640x480 at columns 640-1279, rows 300-779
    (the hardware centres the out viewport: no POINT_OUT method, no
    offset of ours). 1024x768 aspect: 1440x1080 at 240-1679. 1280x1024
    aspect: 1350x1080 at 285-1634. 1920x1200 aspect: 1728x1080 at
    96-1823. 800x600 centre: 800x600 at 560-1359, 240-839. Odd sizes
    scan out too (1351 wide: 285 left, 284 right; 1920x1079: rows
    1-1079); 1350x1080 1:1 with the picture black inside its border
    lines is fine.
  - **The MS2130 drops the picture for a pure black border of certain
    widths.** With OVERSCAN_COLOR 0 (nouveau's value) these out-viewport
    widths on the 1920 raster left the capture card on its no-signal
    picture (128,7,128 after capshot's conversion, not GPU black), every
    time (1350: 8 of 8 runs, with bars, flat grey or flat white pictures):
    1328, 1336, 1341, 1343, 1346, 1349, 1350, 1353, 1354, 1356, 1620,
    1904. Fine: 640, 1337-1340, 1342, 1344, 1345, 1347, 1348, 1351, 1352,
    1355, 1360, 1376, 1440, 1616, 1728, 1913, 1920. No alignment rule
    fits (1328 and 1904 are multiples of 16, 1351 is odd and fine), and
    PDISPLAY dumps of 1350 and 1348 differ only in the viewport words,
    the derived raster window 0x616348/4c (= hblanke+1+x, +width) and
    counters: no error bit. A red border (ff0000) fails the same way; any
    border with no zero channel run lights all of them: 808080, 101010,
    010101, 000010 tested at 1350, 1349, 1328, 1620, 1904. Black
    *picture* content of the same run lengths (a black 1348/1350/1920
    surface) is fine, so it is the hardware's border region specifically,
    which the sink must see differently from picture black (how is
    unknown; nothing distinguishes them in the registers). Consequence:
    `nv50_disp_overscan_color` defaults to 0x010101 (visually black),
    `disp-set --overscan RRGGBB` overrides it, and with that default the
    whole acceptance set above passed in one run. Whether another sink
    minds a black border is for M5's monitor.
  - Also: the source pitch must be a 256-byte multiple (the core
    surface's STORAGE pitch field), so disp-set pads it (1350 wide ->
    5632); a bad pitch now fails loudly instead of returning INVAL
    silently.
- 2026-11-08 (late), **modesetting M3 and M4: our EVO core channel drives
  the capture card at 1920x1080 natively** (`core/disp/`, `nv50tool
  disp-init` / `disp-set`, branch commits `disp: M3:` / `disp: M4:`).
  Card state at the start: EVO idle (0x610010 = 1, 0x610200 = 48000008,
  head 0 placeholder timing 8x5, 0x6194e8 = 0, 0x610024 bit 8 clear: no
  VBIOS handover needed; the VM had last POSTed the card). Verified:
  - `disp-init`: caps copies, 0x610010 = inst >> 8 | 9, 0x61002c = 0x370,
    the core channel comes up (0x610200 = c909001b, then 490e001b idle),
    SET_CONTEXT_DMA_NOTIFIER + SET_NOTIFIER_CONTROL + UPDATE completes
    (notifier 0bef0001 with a timestamp), GET_CAPABILITIES reads back
    0x00345575 in notifier word 1. An UPDATE without a head change
    raises no supervisor interrupt.
  - `disp-set`: head 0 -> DCB 1 (TMDS, SOR0, link 3) at CEA 1080p60
    from a VRAM BO at 0x1010000 (A8R8G8B8, pitch 7680). Three supervisor
    interrupts (0x610024 bits 4, 5, 6; 0x610030 = 2a0/2b0/2b0), stages
    1.0 (OffInt1 of the armed SOR, none the first time), 2.0, 2.1 (VPLL0
    = 10000611 / 00020014 / 200a0016 = 148500 kHz, the very values
    nouveau left), 2.2 (OnInt2 script 0xb661: 31 opcodes, 19 writes,
    incl. 0x61c00c/10/14/18 and the 0x61c0e8/ec INIT_XLAT pairs from
    0x21048; rg clock 0x614200 div 0; SOR clock 0x614300 & 0x707 = 0),
    3.0 (no script: the ROM's TMDS ocfg has clkcmp[1] = 0, "missing IEDT
    RSS 1", nouveau's OUTP_DBG case). Armed state after: head 0 total
    2200x1125, blank 2111-191/1120-40, sync end 43/4, 148500 kHz,
    0x610b70 = 0x101, 0x610200 = 2d0b001b (nouveau's value exactly),
    0x61c004 = 1, 0x61c030 = 38800. The test pattern (8 bars, 1-pixel
    white border, 1-pixel black line, grey ramp) is on the capture card
    pixel for pixel: border at rows 0/1079 and columns 0/1919, bars 240
    px wide, no cropping or scaling; colours right in `capshot.py --raw`
    (black 0,0,0, white 255,255,255). The default capshot plane-swap
    heuristic misfires on this pattern (large flat saturated areas) and
    turns white into (128,255,128): use --raw for the native path until
    the heuristic is revisited. The mode stays up after nv50tool exits
    (vfio's release does not reset PDISPLAY) and a second `disp-set`
    over the live mode works (channel deactivated and re-initialised,
    OffInt1/OffInt2 of the armed SOR run, three stages again).
  - Two hardware answers on the way (both fixed in the code): the EVO
    ctxdma needs nouveau's access bits, flags0 0x0019003d (ACCESS_RW
    0x80000 | PRIV_US | VRAM | 0x3d); with 0x0011003d the engine answers
    ERROR 4 INVALID_ARG code 84 on SET_CONTEXT_DMA_NOTIFIER. And a core
    channel left running must be deactivated (0x610200 bits 4 and 1:0
    off, as nv50_disp_core_fini) before its push address is rewritten,
    else the first method after the re-init gives ERROR 1 PUSHBUFFER_ERR
    code 02; the fini wait for 0x001e0000 to clear times out with
    0x490e0008 left and the init still succeeds.
  - Dump diff (rule 5) against ref/dumps/2026-11-08-nouveau-tmds.txt,
    PDISPLAY 0x610000-0x61ffff after `disp-set` (dump kept with the
    session's scratch files): every head 0 method mirror word we push
    matches (0x610ad0 824414, 0x610ae8 2800bf, 0x610af0 460083f,
    0x610af8 4650898, 0x610b00 4002b, 0x610b08 1, 0x610b10 27d,
    0x610b18/40/48/50 4380780, 0x610b20 101e00, 0x610ac8 cf00, 0x610a38
    f0000001, 0x610a18 301, 0x610ab8 100, 0x610a70 2, 0x610ae0 40000,
    0x610b70 101, 0x610b9c f0000000, 0x610bb8 0), as do VPLL0,
    0x614200/0x614300, 0x61c004/008/00c/010/018/01c/030 and 0x610200.
    Explained differences: 0x610010 (our inst at 0x3fef0000),
    0x610204 (push buffer in VRAM, target 01, vs nouveau's host memory
    03), 0x610028 (nouveau enables the error interrupt of all 9
    channels), 0x610210-0x610280 and the base/overlay mirrors
    0x610858-0x610918/0x617858-0x617918 (nouveau's base, overlay and
    cursor channels; we have only the core, so HEAD_SET_OFFSET 0x610a84
    carries the surface, 0x10100, where nouveau's is 0), 0x6165xx and
    0x61733c (nouveau drives the sink as HDMI with infoframes; we send
    DVI), 0x614a80 (DAC1 clock: nouveau's nv50_dac_clock ran for the
    analog path once), 0x618xxx/0x619xxx (legacy VGA CRTC and palette
    state, from the host's text console under nouveau vs the VM's last
    POST here), 0x616340/44 (raster position), 0x61c090-9c (scrambler
    values), 0x610018 and 0x610080 (counter; last error record).
    Unexplained, harmless so far: 0x61c0e4 bit 13 (80002300 vs
    80000100), 0x610090/98/a0 (0x82c/80c vs 0x80), 0x610c00-08 (5 vs
    2004), 0x610c38 (11 vs 9), 0x616110 bit 7, 0x616310 bit 1, 0x616404,
    0x616470 — candidates for nouveau's HDMI/audio enable or its other
    channels; to settle when the DAC (M5) and HDMI are done.
- 2026-11-08, **framebuffer at VRAM 1 MiB, quiet release (API 5), in the
  VM**: the native desktop at VRAM 0x100000 (out of the VBIOS's VGA
  memory and its EVO instance block at VRAM 0); d3d8test 195/0, d3dtest
  0, ddtest 0 (its "display shows the desktop after the chain" check now
  reads the API's fb_offset), Dink Smallwood 640x480x8 and back (set 10,
  11), shutdown with the quiet release ("released to the VBIOS:
  interrupts off, nothing pending") powers the VM off. DOS boxes not
  retested (deferred to bare metal, modeset-plan.md "DOS boxes on bare
  metal"). 3DMark2001 APS: 110 uncompressed 1:1 frames of both flip
  buffers, taken with the VM paused per sample (QEMU stop, memsave, cont),
  in ~/nvlegacy-traces/2026-11-08-aps/frames-1to1/ for the owner to mark
  the boxes.
- 2026-11-08, **owner's checks on the native path**: 1920x1080 and
  1920x1200 desktops (MODES keys added to Class\Display\0002 by regedit;
  the installed INF predates them) "look and work as they should";
  3DMark2001 SE again: Nature perfect; Advanced Pixel Shader shows small
  white or black boxes (about 8x2 or 10x3 pixels) flashing on the water
  surface in single frames (to capture frame by frame; open). Dink
  Smallwood 640x480x8 title screen with the right palette colours on the
  native LUT (capture). The owner's call: hardware cursor is a must;
  DOS-box work moves to the bare-metal rig, a final stabilisation round
  runs on real hardware.
- 2026-11-08, **release policy LEAVE is the default: the VBIOS takes the
  running channel itself.** With policy FULL (our fini first) the
  shutdown's INT 10h could not light the output again (raster 8x5, SOR
  detached; the VM never powered off). The DOS-box trace had shown the
  VBIOS taking our running channel on its own, even using our instance
  memory (0x610010 stayed ours). LEAVE keeps channel and memory and stops
  the supervisor tick; the next MODE_SET sees the takeover (0x6194e8 bit 1
  / INTR_1 bit 8), finishes the stale engine state without touching the
  channel and re-inits with the handshake. On the card: DOS box full
  screen and back ("mode 1024x768x32 up (set 2)"), a plain shutdown
  powers the VM off. Open: Shut Down with a DOS window still open showed a
  frozen desktop and never finished (the confirmation probably invisible
  after the release); the re-init's own pre-deactivation still waits 2 s.
- 2026-11-08, **full-screen DOS box round trip on the native path works.**
  Register trace through QEMU's monitor (`xp` every ~2.6 ms) during
  Alt+Enter: 0.75 s after the key the VBIOS takes the core channel itself
  (0x6194e8 0x15000000 -> 0x15000003, 0x610200 0x2d0b001b -> 0x0d07001b),
  runs its mode set through EVO (0x610200 bit 31, supervisor 0x610030
  0x2a0 -> 0x2b0 -> 0, 0x6194e8 bits 0x40/0x200/0x400 its stage
  handshake), leaves 0x6194e8 = 0x803 and head 0 at 800x525 (25.18 MHz)
  on SOR0: the DOS prompt is on the capture card. Our release comes ~3 s
  later (SwitchToBgnd). It does not wait for us. Two fixes: the fini
  leaves a channel the VBIOS has taken alone (0x6194e8 bit 1 or INTR_1
  bit 8 seen; deactivating it timed out for 2 s), and the init runs
  nouveau's handshake also on 0x6194e8 bit 1 (bit 8 had been acked by our
  ISR long before; the hardware clears bit 1 3 us after bit 0 is cleared).
  Back with Alt+Enter: "mode 1024x768x32 up (set 2)", desktop on the
  capture card. Left: the init's own pre-deactivation of the channel the
  VBIOS leaves (0x0d02001b after the handshake) still waits its 2 s
  timeout before the core channel comes up (works; to shorten).
- 2026-11-08, **modesetting M7 in the VM: native desktop works, the
  full-screen DOS box does not.** Boot: MODE_LIST probes the EDID, the
  first MODE_SET runs the VBIOS handover (3 us), core channel up, three
  supervisor stages; 1024x768x32 shown 1440x1080 pillarboxed on 1080p
  (columns 240-1679). d3d8test 195/0, d3dtest 0, ddtest 0 failures (after
  the 827d LUT ctxdma fix and ddtest's time-based GetScanLine sampling);
  mode sets 640x480x8/16/32 and back. Full-screen DOS box: the VBIOS
  raised its handover request (INTR_1 bit 8, 0x6194e8 = 0x803) BEFORE our
  release in SwitchToBgnd, left head 0 at the 800x525 VGA timing, no
  picture; core fini timed out (0x0d070008); the return's native set
  failed (5), the VBE fallback's 4F02 failed (014f), desktop dark; the DOS
  box crashed ("illegal operation"). Next: answer the VBIOS's bit-8
  request promptly (tick/ISR: deactivate, 0x6194e8 bit 0) and init over a
  channel left busy. Until fixed, avoid full-screen DOS boxes with the
  native path (SYSTEM.INI [display] NativeDisplay=0 for VBE).
- 2026-11-08, **the VBIOS's EVO state under a VBE desktop** (QEMU `xp` on
  BAR0 in the running VM; Windows at VBE mode 0118, 1024x768x32, the
  capture card driven by the VBIOS after reading the dongle's EDID):
  0x610024 = 0x100 (bit 8 set: nouveau's VBIOS handover path in
  nv50_disp_init will run on a native init after VBE), 0x6194e8 = 0x803,
  0x610200 = 0x48070008, 0x610010 = 1, 0x610030/28/2c = 0, 0x610b70 =
  0x610b74 = 0x101, head 0 clock 0x610ad0 = 0x02824414 and total
  0x610af8 = 0x04650898 (2200x1125: the VBIOS runs CEA 1080p60 and
  scales the 1024x768 desktop itself), 0x61c004 = 1, 0x61c804 =
  0x10000000. Input for modesetting M7.
- 2026-11-08, **a wedged display engine recovers through our forced
  POST; the picture after it needs the VBIOS's own display init.** After
  the M7-prep agent's skip-super test the core channel stayed busy
  (0x610200 = 0x8f0d0008, 0x610030 = 0x800002b0) and nouveau's probe
  failed on it too ("core827d allocation failed: -16"). `nv50tool --force
  post` (script 0 starts with 0x200 = 0, every engine reset) brought it
  back to the VBIOS's idle state (0x610200 = 0x48000008, 0x610030 = 0,
  0x610010 = 1). A native mode set then completed (3 supervisor stages,
  SOR0 attached, 2200x1125 armed) but the capture card stayed dark; the
  PLL and SOR control words match the good M4 state, the differences are
  the head blocks 0x610600-0x61063c and 0x610740-0x6107f4 (head 0 and 1
  look swapped), 0x610080, 0x610ac0/c4, and 0x61c704-0x61c7fc /
  0x61cf04-0x61cffc (1 before, 0 now). Reading: the good state followed
  the VBIOS's x86 display init (INT 10h, VBE) in the VM, which the init
  scripts do not contain. Not a problem for the VxD (the VBIOS always
  initialises first); on Linux, recover with `post --force` and then a
  VM start. Dump: ~/nvlegacy-traces/2026-11-08-after-forced-post-dispset.txt.
- 2026-11-08, **the "card trap" was BAR1/BAR3 left in VM mode; M0 run on
  the card; `make hw-test` passes completely after a VM session.**
  - After a VM session: 0x1704 = 4003fee0, 0x1708 = 80000422, 0x170c =
    80000420 (the VxD's BAR1 DMA object and BAR3 VM); the Linux tools read
    VRAM through them (vram-test 243712 mismatches). The CRTC registers
    CR00/CR1A were set too, so M0's guard rightly called the card POSTed
    (`nv50tool post`: scripts walked only); `post --force` then ran the
    whole POST on the card (432 opcodes, none refused, no timeout; the
    review's GO with the caveat: nothing bound), and vram-test still
    failed. Fix: `nv50_core_open` resets 0x1708/0x170c to 0 when set (as
    nvkm_bar_fini): vram-test 0 mismatches.
  - `nv50tool bios-trace` on the card's PROM: the same instructions as
    the ROM file; strap 0x101000 = 9f42949a selects ramcfg group 6 of 8.
  - `make hw-test`: all suites pass. Fixtures 175 of 179 match the
    interpreter (4 skipped: fragment 1/w != 1), the clip-epilogue fixes
    confirmed; the FF suite: 1103 linked chains pass after the chain
    runner stopped clipping its point by the random scene's clip
    distances (35 chains drew nothing: clip planes had never run in the
    Linux card tests; OPENPOINTS item closed); nv50: 3000 random programs
    and 24 linked vs_1_1 -> ps_1_4 draws, 0 failures.
  - `nv50tool disp-probe` (M2): the capture card's EDID over our own I2C
    on port 0 (0xe138), identical to nouveau's.
- 2026-11-08, **modesetting M0: the VBIOS init-script interpreter and
  POST are in (`core/bios/`), from source, not yet run on the card.** What
  was verified, all by `make test` (core/tests/test_bios.c) on the ROM
  image `~/win98/gts250.rom` and the fake BAR0, not on hardware:
  - The ROM's init tables use 29 opcodes (core/bios/README.md lists them);
    the dry run of every script, subroutine and display script visits
    exactly the instructions envytools' `nvbios -p scripts` lists, same
    offsets, same opcodes (533 instructions, fixture
    core/tests/bios/gts250-scripts.txt via tools/gen/nvbios_fixture.py);
    the POST dry run (nvbios_post: scripts 0-4 then the script at init
    table + 14, 0xddb2) walks 365 opcodes in nvbios's order. The whole
    POST executed against the fake card (all registers 0, strap 0)
    reaches 372 of the 533 instructions and refuses none.
  - The PLL calculator (`nv04_pll_calc` port) with the ROM's VPLL limits
    (VCO1 250-500 MHz, input 4-14, N 20-255, M 1-2; VCO2 500-1000, input
    27-75; P <= 6; 27 MHz) gives N1 34 M1 2 N2 17 M2 15 P 3 = 65025 kHz for
    65000 kHz, i.e. 0x614104 = 00020022 and 0x614108 = 300f0011, the values
    nouveau left in `ref/dumps/2026-11-01-after-modeset.txt`.
  - The MEMORY (0x4008), CORE (0x4028), SHADER (0x4020), VDEC (0x4030) and
    0xe818 PLL limit records have `vco1.max_inputfreq = 0` ("inputfreq
    [14-0]MHz" in nvbios), so nouveau's `getMNP_double` skips every M1 and
    the four RAM_RESTRICT_PLL opcodes of script 0 (via SUB 7, 8, 6, 9:
    MPLL 1100 MHz, shader, core, vdec) end in "failed to prog pll"
    warnings: nouveau's POST of this card never reprograms those PLLs,
    and the port reproduces that. Only the VPLLs are computable.
  - Script 0's ZM_I2C_BYTE at 0xca1a (I2C[0x80] = the table's default
    port 2 = PNVIO loc 3 at 0xe180, address 0x6a, reg 0x80 = 0x86) sits
    under IO_CONDITION 4 right after ZM_CR C[0x8f] = 0, so it never
    executes. (The first draft said nouveau's buses were not enabled at
    POST; the M0 review found nvkm_i2c_preinit runs before nvbios_post,
    i2c/base.c:167-181, so they are, and the port now enables them too.)
  - DCB 4.0 `or` is a bitmask (DCB 0 DAC1 = 2, 1 SOR0 = 1, 2 DAC2 = 4,
    3 SOR1 = 2); nvbios prints the index. The TMDS entries match display
    subtables 6/7 (scripts 0xb822/26/27), the DACs subtable 0 with empty
    scripts, as `nv50_devinit_init` would run them.
  - The POST guard is nouveau's: CR00 and CR1A both zero through the
    0x601000 port mirror means "adaptor not initialised"; otherwise the
    scripts are only walked. `nv50tool post` honours it, `--force`
    overrides it. Not run on the card: the first `nv50tool bios-trace`
    (dry run on the real PROM, strap read) and `post` are the main
    session's, after a host boot that nothing else has POSTed the card
    in (docs/modeset-plan.md M0, section 6).
- 2026-11-08, **the capture card's EDID exists only while its stream is
  open; with it the VBIOS lights TMDS under nv50.drv.** nouveau bound
  with the dongle idle: both DVI-I connectors disconnected, no EDID.
  With an ffmpeg reading /dev/video0: DVI-I-1 connected, a 256-byte EDID
  (ref/dumps/2026-11-08-ms2130-edid.bin), modes from 1920x1080. VM booted
  with tools/vm/capview.sh running: VBE reports 28 modes in 5120 KB (the
  good pattern of 2026-11-06; 27 in 7552 KB without it), and the desktop
  is on the capture card at 1024x768x32 scaled to 1080 lines, colours
  right (black (0, 0, 0); no plane swap: the VBIOS treats the sink as HDMI).
  - Modesetting plan M1 done: dump with nouveau driving TMDS
    (ref/dumps/2026-11-08-nouveau-tmds.txt): 0x610b70/0x610b74 = 0x101
    (0 with the analog monitor, 2026-11-01), head 0 total 2200x1125 (CEA
    1080p60), 0x61c004 = 1, 0x61c804 = 10000001.
  - After the VM session, nouveau's bind re-initialised the card for
    Linux: `make hw-test` passed info and vram-test (0 mismatches) without
    a host reboot. Shader fixtures: 173 of 179 match, 4 skipped (1/w), 2
    clip-distance cases still read wrong words (cause in the entry below).
- 2026-11-08, **the clip-epilogue fixtures with several planes failed on
  the card because the GPU runner never bound the vertex aux c-space.**
  `make hw-test` 2026-11-07 (after 65b00dc): 10_epilogue.txt:211 read
  CLIPDIST0 (o[8]) as 0 and :227 read CLIPDIST1 (o[4]) as 0.25
  (0x3e800000) while the interpreter and the simulator agreed (0.5, 4);
  :244 passed only because its expected distance was 0. The epilogue
  reads the planes from `SH_NV50_CB_AUX` (c-space 1 of the vertex
  program); `shader/tests/gpu/gpu_stage.c run_vertex` bound only the
  user c-space, so the card read an unbound c-space: 0 in one program,
  a stale word in the other (so an unbound c-space does not reliably
  read 0; `cbound` above is about reads beyond a *bound* size). The
  runner now binds the vertex aux buffer (slot 3, as the HAL's
  `upload_aux`) when `aux_count` is set, and :244 expects 3 instead of
  0. The backend's `vp_clip_slot` / result map and the HAL path
  (`vs_constants` binds buffer 3) were right. To confirm on the card.
- 2026-11-07 (late), **Phase 6 gate passed: the owner's go-ahead** ("Go
  ahead", after the 3DMark2001 Nature frames read out of VRAM; the owner
  could not watch on a monitor, the capture card being the only display
  and dark under the VBIOS's output choice). Exit criterion (DESIGN.md
  phased plan): 3DMark2001 SE and most of the game list.
  - 3DMark2001 SE: all 17 tests on the card, 6585 3DMarks (entries
    below); Nature's lake right after the TEXBLT and fog fixes.
  - Shader conformance behind the caps (CLAUDE.md rule 1): d3d8test 195
    checks, 0 failures (vs 1.1, ps 1.1-1.4, fog after ps, state blocks);
    the compiler's fixtures on the card (`make hw-test`, phase 4 suites
    all match; the new epilogue fixtures' runner fix to be confirmed on
    the next fresh card).
  - Games: Max Payne 2 with its pixel and vertex shaders (menus, comic
    intro, cutscene blur, hospital gameplay), Max Payne, UT2003 demo
    (owner-played before the vertex-shader caps; to recheck with
    hardware vertex processing), DX8.1 SDK: 35 of 36 Direct3D samples on
    the HAL (VolumeTexture and RTPatch use features not advertised).
  - Left open (OPENPOINTS §2): the hw-test confirmation, DX9
    applications' shaders (phase6-plan P6), UT2003 on hardware vertex
    shaders, point size from a vertex shader, the shader arena and
    program cache under shader-heavy games.
- 2026-11-07 (late), **Phase 6: d3d8test with shader scenes, 195 checks,
  0 failures; Nature's lake right.**
  - d3d8test (scenes by a Fable agent, tokens assembled at build time from
    tools/win98/d3d8test/shaders.asm): vs 1.1 (m4x4, a0.x, SKIP/UBYTE4/
    SHORT2/D3DCOLOR inputs, D3DVSD_CONST, oD0 saturation, oFog, handle
    reuse), ps 1.1-1.4 (modifiers, co-issue, cnd, lrp, texbem, texreg2ar,
    texm3x2tex, texm3x3tex into a cube, texkill, texcrd/texld/_x8/phase,
    texdepth, projected tex, Q8W8V8U8 signed), fog after ps 1.1 (table and
    vertex, Wine fog_with_shader_test), state blocks with shaders and
    their constants; shader caps checks.
  - Its first run found three driver bugs, fixed: TEXBLT copied
    Q8W8V8U8/V16U16 as DXT blocks (only the first texel row arrived; the
    lake's normal map goes this way); XYZRHW with COUNT3 | PROJECTED was
    not divided (the FF VS now puts the last coordinate into w for
    pre-transformed vertices too); fog behind a pixel shader (compiler
    epilogue, a Fable agent's work: shader/frontend/fog.c, fragment
    position input).
  - 3DMark2001 Nature again (fbdump every 3 s): the lake is rippled water
    reflecting the shore and the trees, 60 fps
    (~/win98/evidence/2026-11-07-p6/nature-after-fixes/).
  - `make hw-test` on a fresh card (host rebooted): every older suite
    matches; the new 10_epilogue fixtures: 4 skipped (fragment 1/w != 1,
    the runner draws at w = 1), 1 failed at negative z (the runner's
    triangle was depth-clipped; fixture moved), 3 clip-plane cases failed
    through a runner bug (it read the VP outputs without the clip
    distances' result-map entries; the card follows Mesa's layout:
    SEMANTIC_CLIP n takes map entries 4..4+n-1, FP inputs from OFFSET).
    Fixed in 65b00dc; to be confirmed on the next fresh card.
  - Capture card as the card's only display (owner's rewiring): BIOS
    screens, the Windows startup menu and safe mode are visible
    (capshot.py); with nv50.drv running the VBIOS lit only the DAC both
    boots (27 modes in 7552 KB, the 2026-11-06 pattern), no picture on
    the capture card until native modesetting.
- 2026-11-07, **Phase 6: application shaders in the HAL; 3DMark2001 SE
  runs every test.** Commits 5d01248, 0306e3a. The caps advertise vs 1.1
  (256 constants) and ps 1.4 (range 8); the HAL compiles the
  applications' tokens at the draw that uses them (hal32/d3d/shader.c,
  draw.c user_prog), user VS with fixed-function PS and the reverse
  included. d3d8test has no shader scenes yet (being written); the caps
  rest on the compiler's fixtures matching on the card (phase 4 gate).
  - 3DMark2001 SE, default benchmark, 1024x768x32, D3D hardware T&L,
    all 17 tests: **6585 3DMarks** (5364 without the shader tests). Every
    game test 59.6-59.9 fps (vertical blank), Nature 59.9, fill rate
    2882/3020 MTexels/s, high polygon count 60.6/59.8 MTriangles/s, EMBM
    59.9, DOT3 60.1, Vertex Shader 60.0 (now on the card; 58.2 through
    the runtime's software shader), Pixel Shader 59.9, Advanced Pixel
    Shader (ps 1.4) 59.8, point sprites 10.7 MSprites/s. Frames read
    with fbdump.py every 12 s (~/win98/evidence/2026-11-07-p6/); not yet
    watched on the monitor by the owner.
  - Before it ran: "device does not support bump normal maps". Nature
    uses a Q8W8V8U8 normal map (512x512, 3 levels) with a ps 1.0
    texm3x3vspec water shader behind the fixed-function VS (FVF
    0xA80442: three 4D texture coordinate sets carrying the tangent
    frame and the eye vector). The DX8 runtime passes Q8W8V8U8 and
    V16U16 as DDPF_FOURCC with the D3DFORMAT number (63, 64); now
    offered and sampled SNORM. A system-memory Blt then copied them as
    DXT blocks (any FOURCC was taken as compressed): the lake showed
    horizontal block garbage; fixed (hal32/blt.c is_dxt).
  - Nature's lake: grey ripple streaks with darker bands (reflected
    tree lines) in the frames; fog behind a pixel shader is not applied
    yet, so its distance haze is missing (phase6-plan P0b).
  - DX8.1 SDK: MFCPixelShader, BumpSelfShadow, VertexShader, DolphinVS
    run on the HAL with hardware vertex processing; VolumeFog too since
    A8R8G8B8 is a render-target format (it fell back to the reference
    rasterizer: "Device does not support this Usage/ResType").
- 2026-11-07, **Phase 5 D7: DX8.1 SDK samples; state blocks, projected
  textures.** All 36 Direct3D samples of the DX8.1 SDK run (table in
  tests/sdk/README.md): 30 on the HAL, the other 6 need features not
  advertised (pixel shaders, volume textures, patches) and offer the
  reference rasterizer. Found on the way (ab6d00b):
  - The runtime sends state blocks (DP2 STATESET) to the driver and
    emulates nothing: 116446 in OptimizedMesh's context, CD3DFont's
    capture and two applies per text draw. Ignored, the font's alpha
    test and blending stayed set; meshes lit with material alpha 0
    vanished, scenes went black. Now recorded and replayed (hal32/README
    D7). Likely to matter for games too.
  - Without `D3DPTEXTURECAPS_PROJECTED` the runtime turns
    `COUNT3 | PROJECTED` into `COUNT2` (HAL log `ttff 2`): BumpWaves'
    water was undivided stripes. Found by a Fable analysis that ran the
    sample's state through the shader frontend, the NV50 backend and its
    simulator on Linux (all correct) and named the missing cap; the HAL
    log confirmed it.
  - CubeMap's teapot: FVF 0x112 (32 bytes) over a 24-byte vertex buffer,
    refused as "vertices past the buffer"; short strides are legal in
    DX8 and now accepted.
  d3d8test 121 checks, 0 failures (new: state blocks; camera-space texgen
  with COUNT3 | PROJECTED, alone and behind BUMPENVMAP); d3dtest 0
  failures. Evidence: ~/win98/evidence/2026-11-07-dx81sdk/.
  - 3DMark2001 SE again: 5364 3DMarks; it sends no state blocks.
  - Max Payne 2 (v1.01): menus, the graphic-novel intro, the in-engine
    cutscene and the first level render right on D3D hardware T&L
    (tests/games.md).
- 2026-11-07, **Phase 5 D7: vertex declarations over 16 streams.**
  `MaxStreams` 16; CREATEVERTEXSHADER without code is parsed into the
  fixed-function layout, each stream's vertex range copied into the ring
  and bound per attribute (hal32/README.md D7). d3d8test: 112 checks, 0
  failures (new: a declaration from user memory; position and colour on
  streams 0 + 1 and 3 + 0, DrawPrimitive at vertex 3 and indexed with base
  vertex 3, the colour stream's stride past its data; a second
  texture-coordinate set on stream 1; normals on stream 1 under a light).
  d3dtest: 0 failures. The runtime's declarations arrive with D3DVSD_END
  inside dwDeclSize, handle 3 (bit 0 set). For fixed-function processing
  the DX8 runtime refuses SKIP and FLOAT4/UBYTE4 colours,
  SHORT2/UBYTE4/D3DCOLOR texture coordinates and SHORT4 normals with
  D3DERR_INVALIDCALL before the driver sees them (d3d8test's probe);
  FLOAT1 point size and D3DCOLOR specular are taken. No game seen so far
  sends a declaration: they use FVF codes, or software vertex processing
  where they want vertex shaders (UT2003, 3DMark2001's shader tests).
  3DMark2001 SE with MaxStreams 16: completes, 5350 3DMarks (5345 and
  5277 before), still no declarations and no refused draws.
- 2026-11-07, **Phase 5 D7: 3DMark2001 and UT2003 watched by the owner.**
  On the analog monitor, host keyboard and mouse in the guest:
  - 3DMark2001 SE: the owner's first look found Dragothic's rider, the
    High Polygon Count creatures and the EMBM creature black and Car
    Chase high detail too dark. Cause: the HAL kept lights in a table
    indexed by the light number and dropped numbers from 32 up; DX8
    applications number lights freely (3DMark2001 uses high numbers, more
    of them in high detail). Lights are now 128 slots keyed by the
    application's index (a3489e6; d3d8test checks a light numbered 1000).
    Rewatched: every fixed-function test looks right; Nature and the two
    pixel shader tests stay "not supported" until phase 6.
  - The fill-rate test hung once (the guest CPU in a page-fault loop in
    ring 0, constant CR2): a 280-character HAL log line overflowed
    hal_log's 256-byte stack buffer (wvsprintf writes up to 1024 without a
    bound). Buffer now 1025 bytes (6db5e20).
  - UT2003 demo (DX8.1, installed from the games disk): "CreateCubeTexture
    failed" at start; fixed by mipmapped cube maps in every texture format
    (b63f6ae, d3d8test 89 checks, 0 failures). The owner played it: "looks
    great", frame rate good most of the time with some drops (not
    measured). It uses software vertex processing (the runtime transforms,
    our DX8 XYZRHW draws).
  - Max Payne: "looked good" (owner).
  - Clicks in UT2003's menus and 3DMark2000's resolution list jumped the
    pointer to the top left: QEMU's USB tablet was still the active
    mouse after attaching the host's devices live (SETUP.md, `mouse_set 2`),
    not the driver.
- 2026-11-07, **Phase 5 D7: the DX8 path; 3DMark2001 SE completes.**
  nv50hal.dll as a DX8-level driver (hal32/README.md D7) on the GTS 250,
  Win98 SE with the DX9.0c runtime:
  - GetDriverInfo2 is asked DXVERSION (0x802 for DX8 applications),
    GETD3DCAPS8 (212 bytes expected), GETFORMATCOUNT and GETFORMAT (52
    bytes each); nothing else so far. A DX8 application's ContextCreate
    passes interface 4. Its default stage states carry D3DTEXF filter
    numbers (MIPFILTER 0), mapped to DX7's in the HAL.
  - The DX8 runtime's CreateSurfaceEx locals are temporary: a vertex
    buffer's local read during the draw had fpVidMem 4; the fault inside
    the HAL hung Windows (screen frozen behind the fault dialog). Its
    video-memory textures' locals likewise ("not a surface of ours", drawn
    white). Fixed by copying the structures at CreateSurfaceEx.
  - `tools/win98/d3d8test`: 52 checks, 0 failures (caps and formats,
    user-memory, vertex-buffer and 16/32-bit indexed draws with base and
    minimum indices, points and lines, transforms and MultiplyTransform,
    the five blend operations, the colour write mask, D3DTEXF point and
    linear magnification, mip filters NONE/POINT/LINEAR). d3dtest: 125
    checks, 0 failures.
  - 3DMark2001 SE (installed from QuickInstall's extras), default
    benchmark at 1024x768x32, D3D hardware T&L: completes, 5345 3DMarks
    (5277 on a second run while frames were read out). Game 1-3 low and
    high 57.7-60.1 fps (vertical blank), Nature, Pixel Shader and Advanced
    Pixel Shader "not supported by hardware", fill rate 2892/3023
    MTexels/s, high polygon count 62.9/62.8 MTriangles/s, EMBM 59.9 fps,
    DOT3 60.0 fps, vertex shader (the runtime's software shader) 58.2 fps,
    point sprites 11.8 MSprites/s. Frames read with fbdump.py every 12 s
    look right (Car Chase, Dragothic, Lobby, fill rate, polygons, DOT3,
    the vertex-shader crowd); not yet watched on a monitor
    (~/win98/evidence/2026-11-07-3dm2001/).
  - Max Payne v1.05 (DX8, from the games disk): the launcher offers D3D
    hardware T&L; at 640x480x32 the main menu, the difficulty menu and the
    in-engine intro cutscene look right in fbdump frames; no refused DX8
    draws or other errors in the HAL log.
- 2026-11-07, **phase 5 gate signed off by the owner; first games.**
  On the analog monitor (VGA on DVI-I port 1; the capture card on port 2
  got no picture this boot, the VBIOS drove the DAC only), with the host's
  keyboard and mouse in the guest and QEMU's Sound Blaster 16 (SETUP.md
  §4, games disk and sound):
  - 3DMark2000 default benchmark: completes, watched by the owner,
    "flawless". Its CPU test reports that it cannot run; the message has
    not been read yet. The VM's CPU (`-cpu pentium3`) has SSE and Win98 SE
    enables it, so the cause is open (OPENPOINTS §2).
  - Unreal Tournament (GOTY, from the games disk, Direct3D renderer):
    "ran like a champ" (owner), sound through the SB16.
  - Deus Ex: hangs at "LOADING" when loading a saved game. The system
    stays up: the guest CPU idles in the APM BIOS (HLT), the fan timer
    keeps logging, no fence-wait timeout in the logs, and Ctrl+Alt+Del's
    Close Program lists "Deus Ex [Not responding]"; the game is blocked,
    not spinning. Last HAL activity: texture creation and two flips of a
    1024x768x32 triple-buffer chain (the second with a flip still
    pending). Not diagnosed (OPENPOINTS §2).
  - Duke Nukem 3D's DOS setup runs in a DOS box from E:.
- 2026-11-06, **garbled output with the host's iGPU as primary display;
  clean with the GTS 250 as primary.** After a cold boot the card's
  output was a garbled dither pattern from the VM's POST on, on the
  capture card and on the monitor (DVI-VGA and DVI direct); the capture
  card works with a MacBook. With the host BIOS set to "Init Display
  First: PEG" the host's own POST and BIOS screens are clean on the card,
  and the VM's output is a picture again (owner, watching the capture
  card). Not explained yet; the setting matches the target machine (the
  card as the only display). Every VM start resets the card (entry
  below), so the setting can only matter through what the host does with
  the card before the VM starts. The 2026-11-04 entry below (18 VBE modes)
  was taken in the garbled setup.
- 2026-11-06, **the capture card decodes the card's DVI RGB as YCbCr**
  (MacroSilicon MS2130 on DVI-I port 1 through a DVI-to-HDMI cable): the
  card's black arrives as RGB (0, 133, 0), which is YCbCr (0, 0, 0)
  converted. DVI carries no AVI InfoFrame, and the card has no colour
  space control (v4l2: brightness, contrast, saturation, hue only). The
  JPEG planes are the original channels: Y = G, Cb = B, Cr = R (R and B
  at half horizontal resolution, 4:2:2); black comes out (1, 0, 1) that
  way. Channel order confirmed on the Win98 boot logo and desktop
  (teal desktop, red/green/blue/yellow flag) the same evening;
  `tools/vm/capshot.py` does the swap.
- 2026-11-06, **after Wednesday's failed start Windows ran the INF's
  16-colour vga.drv, not nv50.drv.** debugcon.log stayed empty for every
  boot since; Display Properties showed 16 colours, 640x480 (the INF's
  `MODES\4\640,480` entry with `drv=vga.drv`; SYSTEM.INI's
  `display.drv=pnpdrvr.drv` is the normal PnP stub). Choosing High Color
  and restarting brought nv50.drv back (VBE 28 modes with the capture
  card on DVI-I port 2), then 1024x768x32. While vga.drv runs desk.cpl
  offers only 16, 256 and High Color; under nv50.drv True Color too.
  Changing the mode live works (ReEnable, self-test ok), but answering
  "keep this setting?" with Y through QEMU's sendkey reverted it twice;
  "restart with the new settings" kept it. FallbackMode did not trigger
  (640x480x16 was offered).
- 2026-11-06, **fan control: the driver runs the VBIOS's linear fan
  mode.** The VBIOS (decoded with envytools' nvbios, then parsed by
  core/therm.c through PROM) puts the fan PWM on GPIO 4 (PWM 0, not
  inverted, func 0x09 with param set), PWM frequency 2500 Hz, duty
  27-100 %, linear from 60 C to 90 C, bump period 500 ms, slow-down
  2500 ms, critical 105 C. It left the PWM at period 4155, duty 3033
  (73 %; read with QEMU `xp` on BAR0 0xe114/0xe118, 0xe100 = 0x5910);
  nouveau's formula gives a period of 4166 for this card (0x410c = 2,
  0xc040 bit 23 set), the driver keeps the VBIOS's. The sensor (0x20400
  after fuse 0x1a8 = 1) read 41-44 C idle at 73 % and 41-42 C under
  3DMark2000 at 73 %. With nv50core.vxd driving it (500 ms ticks): 72 % to
  27 % in 40 s at 43 C, then a full 3DMark2000 run at 27 % peaked at
  48 C, below the 60 C where the curve starts (serial.log "therm:" lines,
  QEMU `xp` every 20 s). No nouveau MMIO dump covers these registers yet
  (rule 5): the writes follow nouveau's code (therm/nv50.c, fanpwm.c) and
  the VBIOS's own register values. A failed timer re-arm or an unload
  leaves the fan at max duty.
- 2026-11-06, **review fixes, verified on the card.** Three review agents
  read the HAL, the VxD/core and the rules. Fixed: the shared-line IRQ
  handler kept claiming interrupts after the core gave up on an
  unhandled source; that source was logged on every polled wait; BO_FREE
  from a client could free a channel's own buffers; client fence waits
  were uncapped (now 10 s); DestroySurface could take another process's
  windowed primary for the flip chain's front; SETRENDERTARGET booked the
  draws before it to the new target; contexts kept destroyed surface
  locals. d3dtest now covers every advertised Z/alpha function, blend
  factor and stencil op, DXT2/DXT4 and Z24X8: 125 checks, 0 failures at
  1024x768x32; ddtest 0 failures (analog output this boot); EnvCube
  right.
- 2026-11-06, **3DMark2000 overflowed the HAL's surface handle table**
  ("CreateSurfaceEx: handle table full" 698 times from halfway through
  the benchmark; the Monday gate runs had the same table, so textures
  may have been missing in later tests unnoticed). Two leaks: a release
  (CreateSurfaceEx with fpVidMem 0) names the top surface only, and
  video-memory surfaces get no release at all, only DestroySurface. The
  HAL now frees an entry with its top surface and on DestroySurface;
  each test then ends with 7 entries. 3DMark's texture tests still hold
  more than 4096 at once, so the table has 16384. Run with the fix: no
  overflow, 4318 3DMarks (1024x768x16, screen read with fbdump.py).
- 2026-11-06, **the VBIOS's picture of the capture card changes from call
  to call.** After a 3DMark2000 run (4305 3DMarks) the VBIOS refused
  4F02 for 1024x768 (0117, 0118: AX 014F) while 800x600 (0114) still set;
  Windows stayed in 3DMark's mode. A fresh POST then set 1024x768 again
  but reported 27 modes in 7552 KB (28 in 5120 KB earlier that day), and
  the capture card got no signal at all: both SORs powered off (bit 0 of
  0x61c004/0x61c804 clear, the bit nouveau's g94.c sets to power one up),
  head 0 at 1024x768@60 (1344x806, 65 MHz) on the DAC only. Reading: the
  VBIOS decides outputs and modes from the display's EDID over DDC at
  POST and at each 4F02, and the MS2130's DDC answers unreliably. Not
  verified (no EDID read of ours). Native modesetting would read the EDID
  itself and choose; until then the capture card is a convenience, not a
  reference, and the gate runs stay on the analog monitor.
- 2026-11-06, **GetScanLine counts the panel's lines on the digital
  output**: ddtest's four flip cases at 640x480 saw 0..1079 (capture card
  on DVI; the VBIOS runs a native 1080-line timing and scales, the
  picture stretched to 16:9; a Mac's 4:3 output keeps its aspect on the
  same card, owner). The head's timing registers do not show it: head 0
  read 800x525 at 25.18 MHz, VBLANK 34..514 (640x480 VGA timing) while
  the screen was at 1024x768 (`xp` on BAR0 0x610ad0..0x610b00, head 1
  placeholders), so scaling the counter by them does nothing. Flips still
  paced at 60 a second. Left for native modesetting (which also sets the
  scaler's aspect). Otherwise ddtest at 1024x768x32 had no failures,
  d3dtest 82 checks, 0 failures.
- 2026-11-06, **ddtest's H0/H1 GDI readback fails on a 16-bit desktop**
  (never run there before; the gate runs were on 1024x768x32, where both
  pass): GDI's GetPixel returns each 5-bit channel one step higher than
  written, 0x18 as 0x20, 0x30 as 0x38 (pixel 103,100), 1 of 121 and 0 of
  121 right. Not yet known whether the test's expectation or the 16-bpp
  readback is wrong (OPENPOINTS.md).
- 2026-11-06, **the capture card needs up to ~1 s after opening before it
  shows the input.** Until then it sends its own "no signal" picture,
  flat grey (7, 7, 7), even with the GTS 250 sending: single frames
  taken 20-25 frames after opening read "no signal" on a running
  desktop, 35 frames later the desktop, and sometimes it is there at
  once (same running VM, five tries). For an hour that evening this
  looked like the VM leaving the card's digital outputs dark; a
  continuous stream through a VM reset showed POST, the boot logo and
  the desktop on DVI-I port 2. capshot.py skips 60 frames and exits 3 on
  the no-signal picture. Also seen that evening (kernel log): every QEMU
  start and every `system_reset` does a secondary bus reset of the card
  (`vfio-pci 0000:01:00.0: resetting`, `unlocked secondary bus reset`),
  so the VM always POSTs a card in its power-on state, whatever the host
  BIOS did with it before.
- 2026-11-04, **a DVI-to-HDMI capture card shrinks the VBIOS's mode list.**
  With a MacroSilicon MS2130 USB capture card ("C1-1 USB3 Video",
  345f:2130) on the GTS 250 through a DVI-to-HDMI cable, attached when
  the VM booted: VBE reported 18 modes instead of 27, and the framebuffer
  the modes need shrank to 1920 KB, i.e. the 9 modes of 1024x768,
  1280x1024 and 1600x1200 were gone and 800x600 was the largest (the
  list itself was not logged). nv50.drv's PhysicalEnable then refused the
  registry's 1024x768x32 and Windows had no display; the capture card
  showed noise, then "no signal". Probably the VBIOS limits VBE modes to
  what it reads from the attached display over DDC (not verified: the
  capture card's EDID was not read). nv50.drv now falls back to the
  largest offered mode inside the requested one (same depth first),
  before GDI is told the screen size (`FallbackMode`, drv16/modes.c). Not
  yet booted with it.
- 2026-11-03, **3DMark2000 Adventure: spikes from the monks** (seen by
  the owner on the monitor; **fixed**, confirmed by the owner on the
  monitor with the VERTEX_ARRAY_FLUSH build below). In some frames some of the
  monks' triangles stretch to the edge of the screen. Hypothesis from the
  code: the HAL copied and bound exactly dwVertexLength vertices per DP2
  call (VERTEX_ARRAY_LIMIT from that count), the GPU reads an index past
  the limit as zeros, and a position (0, 0, 0, 0) has w = 0 after the
  transform. If the runtime batches several DrawIndexedPrimitiveVB calls
  into one DP2 call with a vertex length that does not cover all their
  indices, that happens only in the frames where the batching does it.
  The HAL now scans each call's draw tokens for the highest vertex they
  reference and copies that many (from a vertex buffer surface as far as
  the buffer goes; from user memory only dwVertexLength, as reading on
  could fault), and logs "draws reference N vertices, the call gives M"
  (16 times). To verify: that log line during Adventure, and no spikes.
  - The owner's run with that build: spikes still there, and the log line
    never came, so indices stay within dwVertexLength; not the cause (the
    scan stays as a guard).
  - Next candidate, from Mesa: nv50_vbo.c emits VERTEX_ARRAY_FLUSH before
    a draw whenever user vertex data was uploaded (vbo_dirty); the HAL
    never did, and its vertex ring is rewritten in place on every lap, so
    the vertex fetch may serve what it read at those addresses a lap ago.
    The HAL now flushes after every copy into the ring. Also fixed: a
    batch that wrote two ring segments fenced only the last one. The
    owner's run of Adventure with this build: no more spikes. So the G92's
    vertex fetch does keep data across draws, and CPU-written vertex data
    needs VERTEX_ARRAY_FLUSH before the GPU reads it.
- 2026-11-03, **Phase 5 D6: 3DMark2000 completes** (with the blit fix
  below). Default benchmark, 1024x768x16, Z16, T16, triple buffering, D3D
  hardware T&L, all 20 tests; photographed every 40 s: Helicopter
  (terrain, trees, fog, smoke trails, HUD), Adventure (town, harbour,
  lit houses, ship, water, compass), fill rate, high polygon count
  (several coloured lights), texture rendering speed, bump mapping
  (emboss 1-3 pass, environment), and the between-tests screens. Score
  4306 3DMarks, CPU 478. The Details list (read off photos, small digits
  approximate): game tests 59-60 fps, fill rate about 189 MTexels/s
  single and multi texturing, high polygon count about 9300 kTriangles/s,
  texture rendering speed 8-64 MB 60.2 down to about 57.6 fps, bump
  mapping 60.1 fps. Everything sits at the display's 60 Hz: 3DMark's
  flips come with flags 0 and the HAL waits for the vertical blank, so
  the score says the benchmark runs, not how fast the card is. The
  triple-buffered chain's render target handles cycled 1, 2, 3 in
  SETRENDERTARGET (the D5 handle fix at work).
- 2026-11-03, **Phase 5 D6: 3DMark2000, first runs**.
  - Installed from QuickInstall's `extras/Tools/3DMARK00.exe` (v1.1, the
    free edition: "Purchase Later" at the registration step). The default
    benchmark (1024x768x16, 16-bit textures and Z, triple buffering,
    hardware T&L) ran Game 1 (Helicopter) and Game 2 (Adventure) on the
    card, photographed right, 44-60 flips a second. Then it stopped:
    "3DMark could not initialize your 3D Accelerator ...
    DirectDrawSurface4 ... DDERR_UNSUPPORTED".
  - The last HAL log line before it was a full-screen Blt from a
    system-memory surface onto the back buffer, which the HAL declined
    (DDHAL_DRIVER_NOTHANDLED). Since the managed-texture work the HAL
    advertises DDCAPS_CANBLTSYSMEM with SRCCOPY system-to-video blits,
    and with that cap the runtime does not fall back to its emulation for
    a declined one: the application gets DDERR_UNSUPPORTED. The HAL's
    CPU copy for system memory now takes every plain SRCCOPY of the same
    format onto video memory: our surfaces (textures incl. DXT, offscreen,
    flip chain buffers, render targets with a Direct3D shadow, resolved
    first and marked after), and GDI's screen, through the clip list.
    ddtest checks system-to-video copies (five rectangles, clipped, at 8,
    16 and 32 bpp) against the same copies in system memory: 0 failures.
- 2026-11-03, **Phase 5 D5: a second Direct3D process hung Windows**
  (fixed; ddtest and d3dtest unaffected, they run alone).
  - Seen three times during the SDK survey: MFCTex started while MFCFog
    was open, EnvCube while the Enumerate tutorial was open, and a second
    Boids next to a first. The new process's window stayed white, the
    keyboard was dead, the CPU sat in VMM; system_reset was the only way
    out. Boids next to Notepad was fine.
  - HAL entry tracing (every callback now goes through hal_enter, which
    logs a call that overlaps another process's and the first calls
    after a change of process) showed the second process entering
    ContextCreate and never getting as far as its first log line.
  - QEMU's monitor told the rest. An exception context in guest RAM had
    EIP 78001000 with EAX pointing at the HAL's context array, and the
    HAL's import slot for memset (0xB0297108) held 0x78001000: msvcrt.dll
    in the process that had loaded the HAL. In the second process nothing
    is mapped there (`x/4x 0x78001000`: cannot access memory). The HAL
    lives in the shared arena with one import table; the gcc driver had
    linked memset and memcmp from msvcrt.dll although the Makefile named
    only kernel32 and user32 (docs/toolchain.md, correction).
  - Fix: -nodefaultlibs, memset/memcpy/memcmp in crt.c, and the build
    refuses imports from anything but KERNEL32/USER32. Two Boids now draw
    side by side (contexts 1 and 2, the second at 1129 fps windowed),
    and MFCTex validates and draws (photographed).
  - Found on the way: FindAtomA, which the HAL called on every VxD call
    to validate its per-process handle, thunks to 16-bit KERNEL and takes
    the Win16 lock (KERNEL32 disassembly: `push 21h` / `jmp` to the
    `mov cl, n` thunk dispatcher). Replaced with a marker page in the
    process's private arena, checked with VirtualQuery (no thunk).
  - EnvCube full screen (640x480x16) was almost white on the monitor,
    while windowed it was right. Reading both flip buffers out of the
    guest (QEMU `memsave` through nv50core's BAR1 window, now
    `tools/vm/fbdump.py`) showed one buffer with right frames and the
    other white: every 3D frame went into the buffer at 800d8000, and the
    monitor alternated. Two causes. CreateSurfaceEx registered only mip
    levels and cube faces off a surface's attach list, so the back buffer
    of a flip chain (handle 2) was unknown and EnvCube's SETRENDERTARGET
    back to it after the six cube faces went nowhere. And Flip moves the
    surface handles along with the memory (docs/ddi/handoff.md), so a
    handle has to be resolved to the local that holds it now, not the one
    it was registered with. With both fixed both buffers get frames and
    the photo shows the scene (59.76 fps). Samples that never re-select
    the back buffer by handle were not affected.
  - The first versions of that lookup read surface locals that were
    already gone: the handle table keeps the locals of attached surfaces
    whose release is never announced (a release announces only the top
    surface), and a handle can come back for a new surface, whose
    CreateSurfaceEx then looked the old entry up. d3dtest died in its
    first texture scene ("invalid page fault in module <unknown> at
    0000:b0106fc4", a read of lpSurfMore->dwSurfaceHandle through a freed
    local; the exception context was also found by scanning guest RAM).
    Now only entries registered as flip chain members (DDSCAPS_FLIP) are
    looked into, and CreateSurfaceEx checks the table without reading any
    local.
  - BumpEarth's "Generic application error" on Alt-Enter is the
    sample's: any device rebuild runs InitDeviceObjects again, which
    takes `GetMenuState(IDM_U8V8) == MF_ENABLED` to mean V8U8 is there,
    but the item is checked by then (MF_CHECKED), and the other two
    formats it accepts are L6V5U5 (not offered, above) and a 24-bit
    U8V8L8 nobody has. Maximising the window at 32 bpp (another rebuild)
    fails the same way. It runs right windowed.
  - The D5 survey is complete: all 27 DX7 SDK Direct3D samples and the
    five tutorials, results in tests/sdk/README.md. Two failures are the
    programs' own: BumpEarth's device rebuild (above) and the Enumerate
    tutorial, which gives the T&L HAL device a system-memory Z buffer
    (it tests for IID_IDirect3DHALDevice only); on the HAL device it is
    right. d3dtest: 0 failures after all of today's HAL changes.
  - DirectDraw aliases the card's physical ranges for every process
    (HEAPALIASINFO: A0000, B0000, BAR0 16 MB, BAR1 256 MB, BAR3 32 MB at
    user-writable shared-arena addresses); read from
    DDRAWI_DIRECTDRAW_GBL.phaiHeapAliases while chasing this.
