# What all supported cards share

Here you find the facts that hold for every graphics card the driver
supports: how the card identifies itself, its PCI layout, the VBIOS and
what it leaves behind, POST and reset, the clocks and fan policy, the
MMIO quirks and write-combining. What sets one board apart is in its own
file, [gts250.md](gts250.md), [8800gt.md](8800gt.md) and
[9800gt.md](9800gt.md). Read this file first, then the card's file. A measurement names the board it was taken
on, with the method and date after it.

## Identity

The supported cards carry a G92 (the 8800 GT and the 9800 GT) or its
shrink, the G92b (the GTS 250). NVIDIA calls the generation Tesla. nouveau calls the
chipset NV92, a member of its NV50 family, and both chips report it.

| Item | What it tells | Where it is read |
| --- | --- | --- |
| PCI ID | the board model, `10de:xxxx`. The INF lists each supported ID | `lspci -nn`, the VxD's PCI scan |
| PMC_ID (BOOT0, 0x0) | chipset field 0x92 on G92 and G92b alike, so the NV92 paths of nouveau apply | `nv50tool info`, the VxD's GET_INFO |
| HWUNITS (0x1540) | the units the board has enabled. The bits `0x03ff03ff` are the context program generator's input ([ctxprog.md](ctxprog.md) "The generator in the core"). Bits 28-31 (UNK28, UNK29, VDEC, UNK31) are set and outside the generator's mask | `nv50_core_check` reads it before any write |
| PFB_MEM_AMOUNT (0x10020c) | the VRAM size. It reads 0 on a card nobody has POSTed | `nv50tool info` |
| NV_PFB_COMP_MAX_TAG (0x100320) | `0xfbf`: 4032 tag cells, one per 64 KiB page in SINGLE mode, 252 MiB of compressible VRAM. Set by the hardware or VBIOS, read and never written by nouveau | `core/comptag.c` log line |
| Strap (0x101000) | the crystal (27 MHz) and the VBIOS's ramcfg group | `nv50tool clocks`, `bios-trace` |

The values each board reads are in its file ("Identity" in
[gts250.md](gts250.md#identity), the tables in
[8800gt.md](8800gt.md#identity-and-what-differs) and
[9800gt.md](9800gt.md#identity-and-what-differs)).

### PCI resources

| BAR | Size | Type |
| --- | --- | --- |
| BAR0 (MMIO) | 16 MiB | 32-bit, non-prefetchable |
| BAR1 (VRAM aperture) | 256 MiB | 64-bit, prefetchable |
| BAR3 (instance memory aperture) | 32 MiB | 64-bit, non-prefetchable |
| BAR5 | 128 B | I/O |
| Expansion ROM | 128 KiB | |

(`lspci -vv`, card A, 2026-11-01. Card B and the 8800 GT show the same
BAR sizes.) The link is PCIe 2.0 x16: in the host's PCIe 3.0 slot the
card trains at 5 GT/s at most and drops to 2.5 GT/s when idle (sysfs
`current_link_speed`). The VxD maps BAR0, BAR1 and BAR3 with `_MapPhysToLinear`.
Three load/unload cycles get the same linear addresses. BAR3's upper
16 MiB is the VBIOS's VBE alias of VRAM 0 on every board (`nv50tool
vbe-fb`, before and after `init`), see
[bringup.md](bringup.md) "Instance memory and the VRAM heap".

### Under VFIO

- `reset_method` offers `bus` only: a G92 has no FLR. What a bus reset
  does: "POST and reset behaviour" below.
- Interrupts are INTx (PCI 0x3C). In the VM VPICD virtualizes the line
  as shareable, and the VxD's handler claims it only when PMC_INTR shows
  a source ([bringup.md](bringup.md) "Interrupts").

### PMC_ENABLE (0x200) in the states seen

| State | 0x200 | Evidence |
| --- | --- | --- |
| Never POSTed since power-on (UEFI host, nothing loaded) | `40030000` | `nv50tool info`, 2026-11-01 |
| After the VBIOS's own POST (option ROM in the VM, or the host's CSM) | `c0110111` | `nv50tool info`, VxD REG_PEEK, 2026-11-01 |
| nouveau running, also ours after `nv50_core_init` | `dff3d113` | `nvapeek`, `nv50tool init`, 2026-11-01 |

## The VBIOS

The VBIOS brings the card up at power-on, holds the tables the driver
reads and serves INT 10h. Each board has its own build: the versions
and the values of their tables are in the card files.

### Image

- Every image seen is a legacy x86 image with no UEFI image (the PCIR's
  last-image bit). A UEFI host with its own graphics first never POSTs
  the card for that reason.
- `nv50tool rom` reads it from PROM through BAR0 over VFIO, without
  nouveau's 0x50 bit-0 step. `nv50tool bios-trace` walks the same
  instructions on PROM as on the ROM file (2026-11-08).
- The image is not in the repository: it is NVIDIA's firmware
  ([decision of 2026-10-30](../history.md#2026-10-30-no-vbios-in-git)).
  Tests that need it take `NV50_TEST_ROM` and skip without it. No
  listing of it is committed either: `test_bios` makes the nvbios
  listing of the init scripts from the ROM at test time
  (`tools/gen/nvbios_fixture.py`), and the always-on comparison runs on
  a synthetic ROM (`core/tests/bios/synthetic-scripts.txt`).
- **The POST sets the ROM shadow.** After the VBIOS's POST in the VM,
  config 0x50 bit 0 is set (the ROM window 0x619f04 reads `001ffe09`
  on the 8800 GT), and under the driver too. PROM then reads garbage
  until the bit is cleared, as nouveau's `nvkm_pci_rom_shadow` does and
  the driver's own PROM reads do. Over VFIO on the host it reads clear.
  The card-information report clears it for its PROM read too, puts it
  back and reads it back: in plain DOS the 8800 GT's reads `00000001`
  before and after (the VM, 2026-12-14), and so does card A's on the
  test PC, a real PC, in MS-DOS mode after a restart (2026-12-15). The
  PROM image read that way equals the archived one byte for byte on
  both.
- **The copy at C0000h is the runtime image, not the image.** The POST
  cuts the image's tail off and reuses part of what stays. The two
  images of each card, from NV50INFO's packages, compared byte by byte
  and through their BIOS.TXT (`nv50tool bios-info`) table by table
  (2026-12-15):

  | Board | Copy of PROM | Bytes that differ | Tables not intact |
  | --- | --- | --- | --- |
  | the 8800 GT | 52736 of 58880 bytes | 5332: 5304 from 0xb591 to the copy's end, 28 below in short runs | the thermal table (0xd61d, past the copy's end), the performance table (0xbe77, overwritten) |
  | card A | 54272 of 60928 bytes | 5783: 5754 from 0xba21 to the copy's end, 29 below in short runs | the thermal table (0xde13, past the copy's end), the performance table (0xc349, overwritten) |

  The DCB, connector, I2C, GPIO and external-device tables, the PLL
  limits, the display script table and the RAM configurations are byte
  for byte PROM's on both. The init table's scripts lie in the reused
  part or past the copy's end. Card A's copy read twice under Windows
  is the same byte for byte. A package with the copy alone has the
  intact tables judged and the others not
  ([tools/cardinfo/README.md](../../tools/cardinfo/README.md)
  "BIOS.TXT").
- **An option ROM file handed to a VM must be the installed card's.**
  SeaBIOS runs it, so another board's file runs that board's init
  scripts and memory setup on this card. Without a file SeaBIOS runs
  the card's own ROM.

### Tables the driver reads

The DCB 4.0 (outputs, connectors, I2C ports), the I2C table, the
display script table and OnInt2 scripts, BIT 'A' (the DAC test value),
the PLL limits (VPLL ranges), the performance table (reported only), the
thermal, fan and GPIO tables (`core/therm.c`) and the external-device
table (a fan chip). The parsers are in `core/bios/`, card A's values in
[gts250.md](gts250.md) "Tables (DCB, I2C, display scripts, PLL limits)".

### Init scripts and POST (`core/bios/`)

- The interpreter runs the scripts as nouveau's `devinit` does. The POST
  runs init scripts 0-4, then the script at init table + 14. Script 0
  begins with 0x200 = 0: every engine is reset.
- **POST guard** (nouveau's `devinit/nv50.c:96-103`): CR00 and CR1A both
  zero through the 0x601000 port mirror means "adaptor not
  initialised". Otherwise the scripts are only walked. `nv50tool post`
  honours it, `--force` overrides it.
- The RAM_RESTRICT_PLL opcodes of script 0 (MPLL, shader, core, vdec)
  end in "failed to prog pll" in nouveau and in our port: nouveau's
  POST never reprograms those PLLs, and neither does ours. The PFB
  register groups (RAM_RESTRICT_ZM_REG_GROUP) do execute.
- nouveau enables the I2C buses before the POST (`nvkm_i2c_preinit`),
  and the port does too, so a script's I2C writes reach the wire.

| Board | Script walk | POST on the card |
| --- | --- | --- |
| card A | a dry run visits exactly the 533 instructions `nvbios -p scripts` lists. The POST dry run walks 365 opcodes in nvbios's order, the POST against the fake card reaches 372 and refuses none (`make test`) | `nv50tool post --force`: 432 opcodes, none refused, no timeout (2026-11-08) |
| card B | `bios-trace` walks 381 opcodes, none refused (2026-11-14) | |
| the 8800 GT | | `nv50tool post`: 360 opcodes, none refused, with IO_RESTRICT_PROG and IO_RESTRICT_PLL2 (2026-12-12) |

### VRAM the VBIOS owns (CLAUDE.md rule 6)

- The first 256 KiB: the VGA planes, the font and the VBIOS's own EVO
  instance block (0x610010 = 1 at boot points at VRAM 0). A native
  desktop placed at VRAM 0 overwrote them, so the native framebuffer
  sits at VRAM 1 MiB (2026-11-08, [display.md](display.md)).
- The last 1 MiB.
- nouveau does not read these from the card: `ram/ramnv50.c:546-547`
  hardcodes `rsvd_head` 256 KiB and `rsvd_tail` 1 MiB. Ours are the
  same.
- The core's instance-memory carve-out sits right below the tail: 16 MiB,
  BAR3's lower half (VRAM `0x3ef00000` on a 1 GiB card, `1ef00000` on
  512 MiB, [bringup.md](bringup.md) "Instance memory and the VRAM
  heap").

### State the VBIOS leaves

- BARs: BAR1 is a linear window (0x1708 = 0x170c = 0) and 0x1700 (the
  PRAMIN window) = `00003ff0`. A VBE mode set (0x118 with the
  keep-memory bit) leaves 0x1700, 0x1708 and 0x170c as they are, also
  when our BAR VMs are set up (`80000422`/`80000420`) (VxD REG_PEEK in
  the VM, one mode, 2026-11-01).
- Display: the EVO and head state under a VBE desktop, the handover
  request and the VBE mode list are in [display.md](display.md).
- Fan, thermal input and clocks: per board, in the card files. The
  clocks are the boot level, not the 3D level ("Clocks" below).

## POST and reset behaviour

| Fact | Evidence |
| --- | --- |
| A UEFI host with its own graphics first does not POST the card: VRAM size reads 0 (0x10020c = 0), PTIMER reads 0 and stands still, PMC_ENABLE `40030000`, PFB 0x100200-0x10020c all 0. `nv50tool info` still exits 0 | `nv50tool info` after a host boot, 2026-11-01 |
| On a card nothing has POSTed, reads beyond PMC and PTIMER can hang the whole host: the card report's register walk froze a UEFI host twice on a GeForce 9800 GT (10de:0614), with no kernel message. Which read hangs is not known. `nv50tool info` on the same card was fine. So the report reads only PMC and PTIMER on such a card (`tools/cardinfo/README.md`) | the dev host, 2026-12-22 |
| With "Init Display First: PEG" the host's CSM runs the legacy ROM at boot, a full POST: PMC_ENABLE `c0110111`, VRAM and PTIMER live | card B, 2026-11-14 |
| The option ROM run by SeaBIOS in the VM POSTs the card: PFB as nouveau sets it, PTIMER runs, PMC_ENABLE `c0110111`. It POSTs a warm card as well as a cold one | `nv50tool info` after a VM run, 2026-11-01. Card B cold after a warm host reboot, 2026-11-14 |
| vfio-pci's secondary-bus reset (on every open and release, every QEMU start and `system_reset`, 1.1 s each) **does not reset the GPU core**: PTIMER kept counting across resets (0x33356c29fa0 -> 0x33854ae0f80 = 21.4 s, the wall-clock interval), PMC_ENABLE stayed `dff3d113`, PFB unchanged | kernel log (`unlocked secondary bus reset`), `nv50tool info`, 2026-11-01 and 2026-11-06 |
| So every VM start POSTs a card that still holds the last session's engine state, and every guest restart's VxD brings the engines up over the previous boot's state. Six restarts in a row with the GDI channel open work | 2026-11-02 |
| After a VM session the VxD's BAR setup stays: 0x1704 = `4003fee0`, 0x1708 = `80000422`, 0x170c = `80000420`. Linux tools then read VRAM through the VxD's mappings (`vram-test`: 243712 mismatches), and `post --force` does not help. `nv50_core_open` resets 0x1708/0x170c to 0 when set (as `nvkm_bar_fini`): 0 mismatches, `make hw-test` passes without a host reboot | `nv50tool`, 2026-11-08 |
| After nouveau unbinds: 0x1708 = 0x170c = 0 (`bar/nv50.c:61/:81`), 0x1700 = `00003fd0`. nouveau's unbind logs `fifo: CACHE_ERROR - ch 1 [(udev-worker)] subc 4` for methods 0x0000 (data 0x74c1), 0x0180, 0x0184, 0x0188: its own kernel channel on its way out. nouveau's bind after a VM session re-initialises the card | kernel log, `nvapeek`, 2026-11-01 and 2026-11-08 |
| A display engine wedged busy (0x610200 = `0x8f0d0008`) recovers through `nv50tool --force post` to the VBIOS's idle state (0x610200 = `0x48000008`, 0x610030 = 0, 0x610010 = 1). A native mode set after that stays dark until the VBIOS's x86 display init (a VM start) has run ([display.md](display.md)) | 2026-11-08 |
| Windows' "Restart in MS-DOS mode" runs no POST: the card is as the driver's System_Exit left it ([display.md](display.md) "Release and DOS boxes"). After W98NV50 the VBIOS in that DOS session lists 19 VBE modes, none above 800x600, where it lists 30 after a POST and after Windows' VGA driver. The rest of what stays is in `tools/cardinfo/README.md` "What the package holds" | NV50INFO, the 8800 GT in the VM, 2026-12-15 |
| D3hot: the host boots with `vfio-pci.disable_idle_d3=1`, a precaution for the POST state. No D3hot transition has been observed or tested | [decision of 2026-10-30](../history.md#2026-10-30-disable-idle-d3) |

**The option ROM loops when another device answers the VGA I/O range.**
With the host's integrated graphics still decoding VGA I/O (PCI COMMAND
`0407`) the ROM read Intel's values from 0x3c0-0x3df and looped, making
progress in bursts of ~250k VGA register reads (0x3cc, CR22, CR4B), or
ran into empty memory (KVM "emulation failure" at EIP 0xa0000). With the
decode off (`COMMAND=0406`) it finishes (40 s QEMU trace, 2026-11-01).
`tools/vm/igpu-vga.sh` does this around every VM run
([../environment.md](../environment.md) 5.7).

## Clocks

- **The driver keeps the card at its boot clocks**, the level the VBIOS
  programs at POST. Compatibility and stability come first, and
  reclocking, GDDR3 memory above all, is out of scope
  ([decision of 2026-11-09](../history.md#2026-11-09-boot-clocks)).
  nouveau does not reclock a G92 either (`g84_clk_new` allows it from
  0x94). The perf table and the PDAEMON registers are not decoded beyond
  the levels.
- All three cards boot with the core at 399.6 MHz and the shaders at 810
  MHz. The memory clock differs per card, and so does the 3D level
  NVIDIA's driver would select. Each card file has its clock table.
- `nv50tool clocks` reads them: `core/clk.c` is nouveau's
  `nv50_clk_read` for 0x92, the levels come from `bios/perf.c
  nvbios_perfEp`, and `test_clk` checks the decode against values worked
  by hand. The VxD's CLOCKS_GET and the HAL's profile summary report the
  same.
- PTHERM's thermal clock divider does not show in the PLL registers.
  `nv50tool clocks` prints its four registers and says when it acts
  ([8800gt.md](8800gt.md) "The halved core clock").

## Thermal and fan

The temperature sensor is 0x20400 in raw degrees, valid when fuse 0x1a8
= 1 (nouveau `g84.c:30-38`). A board cools its GPU in one of two ways:
a PWM fan on a GPU GPIO that the VBIOS's fan table describes
([gts250.md](gts250.md#thermal-and-fan),
[9800gt.md](9800gt.md#fan-and-temperature)), or a fan controller chip on
I2C that runs the fan by itself ([8800gt.md](8800gt.md) "The 8800 GT's
fan controller").

### What the driver does (`core/therm.c`)

- **A PWM fan in linear mode in the VBIOS**: the driver runs the
  VBIOS's curve. Duty from the VBIOS's minimum to 100 % over its linear
  range, 3 % steps at its bump and slow-down periods, 100 % at and above
  the top of the range and when the sensor cannot be read. It keeps the
  PWM period it finds and computes the duty with nouveau's rounding. A
  failed timer re-arm or an unload leaves the fan at maximum duty
  (`nv50_therm_safe`). Modes: **auto** (the curve), **fixed N** (a floor
  under the curve, raised to the VBIOS's minimum), **do not control**
  (the PWM put back as the VBIOS left it and never touched again).
- **A PWM fan with trip points in the VBIOS** (entries 0x24, which win
  over a linear entry in the same table, as in nouveau's
  `bios/therm.c`): the driver runs nouveau's trip mode
  (`therm/base.c` `nvkm_therm_update_trip`). From a point's temperature
  up the fan runs at its duty. On the way down it keeps that duty until
  the temperature falls the point's hysteresis below it. Below the
  first point it runs at the VBIOS's minimum. The steps, the range and
  the modes are the linear curve's, and from the highest point up a
  step up goes there at once. The driver sorts the points by
  temperature and raises a duty below the one under it, so a hotter
  GPU never gets a slower fan. It leaves the fan alone when the table
  would stop it below the first point (a minimum of 0 %, or no duty
  range) or holds more than nouveau's 10 points (`therm: a PWM fan on
  GPIO N with trip points the driver does not drive`). The start logs
  the points once (`therm: trip points`).
  Trip mode runs on the 9800 GT ([9800gt.md](9800gt.md) "Fan and
  temperature"), whose card stayed below its first point in every test
  so far. The GTS 250s and the 8800 GT have no trip points.
  `test_therm` checks it against nouveau's code worked by hand.
- It does not program the hardware thermal alarms nouveau sets
  (0x20480/0x204c0/0x204c4/0x20414): they raise PBUS interrupts the
  core has no handler for. The polled curve goes to 100 % instead.
- **No PWM fan with a curve**: the fan is left alone (`therm: no PWM
  fan in linear mode in the VBIOS`).
- **The sensor off after POST** (0x20400 reads 0 with bits 1:0 of
  0x2000c set): the driver makes the two writes of nouveau's
  `g84_sensor_setup` at init, and only then.
- **PTHERM's thermal input 1** armed with the wrong polarity: the
  driver sets the polarity ([8800gt.md](8800gt.md) "The halved core
  clock").
- The fan tick logs its worst lateness of each minute when it reaches
  5 ms (`therm: tick: up to N ms late`, `vxd/main.c`). On the test PC a
  session with five DOS boxes shows 3 ms of drift a minute on the
  desktop and 16 to 26 ms in a DOS box, no single gap (2026-11-18).

## MMIO quirks

- **Reads in PFB 0x100000-0x100fff can raise PBUS MMIO read faults**
  (0x1100 bit 3). Under nouveau, nv50tool's dump ranges logged `bus:
  MMIO read of ... FAULT at 1000xx` (`bus/nv50.c:63`, rate-limited to 10
  lines) at a dozen addresses from 0x100010 to 0x100100 over two runs: a
  sample, since the handler reports the address latched in 0x9084
  (`NV_PTIMER_MMIO_FAULT_ADDRESS`) when it runs. A faulting read returns
  0, nouveau acks 0x1100 bit 3 (`bus/nv50.c:68`), and kmscube ran
  normally afterwards. All 38912 registers of the ranges read without an
  nva error (`nvapeek`, 2026-11-01). Over VFIO nobody acks the
  interrupt.
- A register read through the VxD (REG_PEEK) costs 1.35 us in the VM
  (2026-11-02).
- **A CPU read of VRAM through BAR1 is one uncached bus read**, whatever
  its width: about 1.3 us per 32-bit read in gdibench (VM, 2026-11-02),
  about 0.82 us a read, byte and dword alike, in gl/'s read-backs in
  the VM and on the Linux host (131072 depth reads in 108 ms, 262144
  byte reads in 215 ms, `gltest readspeed` and `build/gl-gpu
  readspeed`, card B, 2026-11-29). gl/ reads back through system memory
  for that reason (`gl/design.md` sections 3 and 11).
- The display engine's VGA CRTC mirror (0x619400 + index) takes byte
  writes only as part of a dword, clobbering the dword's other three
  registers ([display.md](display.md)).
- The PFIFO channel control area takes 32-bit accesses only. Two 16-bit
  stores to IB_PUT hang the pusher ([bringup.md](bringup.md)).

## BAR1 write-combining

- **BAR1.** Windows 98's MTRR.VXD (VxD 004Ah,
  `MTRRSetPhysicalCacheTypeRange` FRAMEBUFFERCACHED, as display drivers
  use it) answers STATUS_NOT_SUPPORTED (`c00000bb`) in the VM
  (2026-11-02) and takes BAR1's range on the test PC (`bar1:
  write-combining through MTRR.VXD`, 2026-11-19). Where it refuses,
  nv50core.vxd sets PAT entry 4 to WC and bit 7 (PAT) in BAR1's 4 KB
  PTEs, after checking that each PTE maps BAR1's physical page (page
  directory through CR3 and `_MapPhysToLinear`). The PAT MSR reads
  `0007010600070106` before ([../ddi/runtime.md](../ddi/runtime.md) 13).
- Effect: CPU writes into VRAM rise from about 100 MB/s to about 2.9
  GB/s, and reads stay uncached at about 3 MB/s (gdibench, the VM,
  2026-11-02, per operation in [2d.md](2d.md) "CPU access to VRAM (for
  comparison)").
- **On the Linux host BAR1 stays uncached**: vfio-pci maps a BAR
  uncached, so every CPU store is a bus write of its own, about 40 ns
  whatever its width: 16-byte stores about 400 MB/s, byte stores and
  `rep movsb` (a byte at a time on uncached memory) about 25 MB/s
  (`build/gl-gpu texspeed`, card B, 2026-11-28). glibc 2.43 takes `rep
  movsb` in memcpy from 2048 bytes up to 1.125 MiB and `rep stosb` in
  memset above 2048 bytes (`ld.so --list-diagnostics`), so `build/gl-gpu` runs itself with both
  thresholds out of reach (`tools/linux/gl-gpu/gl_gpu.c`
  `uncached_copies`). The guest's write-combined BAR1 takes the same
  uploads several times faster (`gl/design.md` 11).
- **The VBE modes' linear framebuffer is not in BAR1** but at BAR3 +
  16 MiB ([display.md](display.md) "Framebuffer address"), which a DOS
  program maps itself. The VxD asks MTRR.VXD for write-combining there
  too (`core/os/win9x_vxd.c` `lfb_write_combine`, `LfbWC` 0 in the
  settings key turns it off) and logs the CPU's MTRRs. MTRR.VXD refuses
  this range in the VM (8 variable ranges, default type 6, range 0
  uncached from `80000000`) and on the test PC (`c0000001`, the
  firmware's uncached range over `f0000000`-`ffffffff` covers BAR3,
  2026-11-19). The VxD then falls back to PAT on its own mapping of
  those 16 MiB, the mapping a DOS program gets (`bar3: ...
  write-combining through PAT entry 4 (...), 4096 pages`). PAT
  write-combining holds under an uncached MTRR. The effect:
  [display.md](display.md) "The VBE framebuffer's caching".

## What differs per card

| Item | [GeForce GTS 250](gts250.md) | [GeForce 8800 GT](8800gt.md) | [GeForce 9800 GT](9800gt.md) |
| --- | --- | --- | --- |
| Chip | G92b | G92 with one TPC fused off | the 8800 GT's |
| PCI ID | `10de:0615` | `10de:0611` | `10de:0614` |
| BOOT0 | `092a80a2` | `092880a2` | `092a00a2` |
| Unit mask 0x1540, TPCs | `f30f00ff`, 8 | `f30f007f`, 7 | `f30f007f`, 7 |
| VRAM | 1 GiB | 512 MiB | 512 MiB |
| Boot clocks (core / shader / memory) | 399.6 / 810 / 399.6 MHz | 399.6 / 810 / 499.5 MHz | 399.6 / 810 / 399.6 MHz |
| Top performance level | 760 / 1836 / 1150 MHz (card A), 675 / 1620 / 1000 MHz (card B) | 600 / 1500 / 900 MHz | 600 / 1500 / 900 MHz |
| Fan | PWM on GPIO 4, linear curve from the VBIOS, driven by `core/therm.c` | an ADT7473 on I2C port 2 runs it, the driver leaves it alone | PWM on GPIO 9, trip points from the VBIOS, driven by `core/therm.c` |
| Outputs | two DVI-I | two DVI-I | DVI-I, VGA and HDMI, the HDMI not driven |
| Thermal input 1 | not armed | armed with the wrong polarity, fixed at init | not armed |
| Context program, generated by the core for the mask | 259 words, context 0x66700 bytes ([ctxprog-nv92-tpc8.txt](ctxprog-nv92-tpc8.txt)) | 240 words, context 0x66600 bytes ([ctxprog-nv92-tpc7.txt](ctxprog-nv92-tpc7.txt)) | the 8800 GT's |

Other boards differ in the same rows and in one more: a board's DCB can
pair its encoders wrongly, as an XFX GTS 250's does, which the driver
repairs as nouveau does ([display.md](display.md) "Outputs and
connectors"). The images and what each shows:
[../plans/tesla.md](../plans/tesla.md) section 2.

## Adding a card: what to read off it

The 8800 GT shows the way ([8800gt.md](8800gt.md)). `NV50INFO` in
plain DOS, or `nv50tool report` with the card on vfio-pci, reads points
1 to 6 in one go and
`tools/cardinfo/check` says what the driver needs for the card
([tools/cardinfo/README.md](../../tools/cardinfo/README.md)). Read and
record in a new `docs/hw/<card>.md`:

1. **PCI ID, subsystem, BARs** (`lspci -nn`, `lspci -vv`). A new ID
   goes into the INF and the names the drivers show.
2. **BOOT0 and 0x1540** (`nv50tool info`, `peek 1540`). The core
   generates the context program for any unit mask and refuses one
   without a TPC or a partition. A mask joins the confirmed ones after
   its run on the card ([ctxprog.md](ctxprog.md) "Confirmed masks").
3. **VRAM, PFB and the strap**: 0x10020c, 0x100200, 0x100204, 0x101000,
   0x100320.
4. **The VBIOS**: its version (`nv50tool rom`), refused opcodes
   (`bios-trace`, `post`), the DCB, I2C, GPIO, thermal, fan and
   external-device tables (`nvbios`, `disp-probe`, `nv50tool dcb`).
5. **The clocks**: boot clocks, levels, PTHERM's divider (`nv50tool
   clocks`, `clocks --rom`).
6. **The fan and the sensor** (`nv50tool therm`, `fanctl`).
7. **The outputs** each port drives (`disp-probe`, `disp-set`).
8. **The throughput** against a known card (`shader-gpu bw`): a figure
   far below the clocks' promise points at a divider.

Then `make hw-test`, the stress test and the guest test programs
([../testing.md](../testing.md)).

## nouveau reference material (rule 5)

| File (`ref/dumps/`) | What |
| --- | --- |
| `2026-11-01-after-modeset.txt` | `nvapeek` after nouveau set 1024x768 on the analog monitor (card A) |
| `2026-11-01-after-3d.txt` | after `kmscube -D /dev/dri/card1` (Mesa 26.0.8, renderer "NV92", OpenGL ES 3.0). Against after-modeset: 600 PGRAPH, 135 PDISPLAY, 5 PFIFO, 5 PTIMER, 2 PBUS, 1 PFB registers differ |
| `2026-11-01-nouveau-bind-warm.trace.xz` | complete mmiotrace of nouveau binding a warm card plus kmscube, with phase marks (2066279 events, 0 overrun, 0 dropped). [bringup.md](bringup.md) compares against it |
| `2026-11-01-vbe-modes.txt` | the VBE mode list (GRUB `videoinfo`) |
| `2026-11-08-nouveau-dac-clone.txt` | nouveau driving DAC2 from head 1 at 1920x1200 |
| `2026-11-08-nouveau-tmds.txt` | nouveau driving TMDS to the capture device at 1080p60 (cited by `core/tests/test_disp.c` and [display.md](display.md)), with its `.raw` |
| `2026-11-08-ms2130-edid.bin`, `2026-11-08-ev2436w-edid.bin` | the EDIDs of the capture device and of the analog monitor |
| `2026-11-10-nouveau-fan.txt` | nouveau driving the fan, PNVIO and PTHERM included |
| `2026-11-14-newcard-fresh-vfio.txt` | `nv50tool dump` of card B on vfio-pci as it arrived |
| `2026-11-14-newcard-nouveau-after-modeset.txt` | card B after nouveau's modeset ([gts250.md](gts250.md) "The two boards") |

## Not understood

- **Which addresses raise a PBUS MMIO read fault.** Only a rate-limited
  sample is known ("MMIO quirks"). Reading 0x9084 after each register
  over VFIO would give the full set. What `nv50tool dump` does about
  them is in `docs/open-points.md`.
- **A card nouveau never touched since power-on under vfio's bus
  reset** after a power-off (not a warm reboot) is not observed.
- **D3hot** is never observed. The precaution stays.
- **The VBE mode list after the driver.** After W98NV50 and "Restart
  in MS-DOS mode" the VBIOS offers no mode above 800x600 (4F00h, the
  8800 GT in the VM, 2026-12-15). Its display state, the DACs' and
  SORs' control and the DDC lines are the suspects. Whether a PC shows
  it too is not checked.
- **MTRR.VXD in the VM**: why it refuses BAR1 there (`c00000bb`), and
  how vmdisp9x's vesamini logged "MTRR write-combining over the LFB"
  there (2026-11-01) while it refuses. Whether guest MTRRs take effect
  at all under nested paging is not checked.
