# The card: MSI GeForce GTS 250 (G92b, NV92)

This document describes the board as a whole: its PCI identity and BARs,
the VBIOS (tables, init scripts, the VRAM it owns, the state it leaves),
POST and reset behaviour, clocks, thermal and fan control, MMIO quirks
and CPU write-combining. It is for anyone who touches the card below the
engines. The display, the 2D and 3D engines and the core bring-up have
their own documents (`README.md` in this directory lists them). Every
number was read on the card, with the method and date after it, and
"(log DATE)" points at the dated entry in `docs/hw/history.md`.

## Identity

| Item | Value | Evidence |
| --- | --- | --- |
| PCI ID | `10de:0615` rev a2 | `lspci -nnk`, 2026-11-01 |
| Subsystem | MSI `1462:1543` | `lspci`, VBIOS PCIR, 2026-11-01 |
| Functions | one, no HDMI audio function | `lspci`, 2026-11-01 |
| PMC_ID (BOOT0, 0x0) | `092a80a2`: chipset 0x92. The G92b reports 0x92, so the NV92 context program applies (`docs/hw/ctxprog.md`) | `nvapeek` under nouveau, `nv50tool info` over VFIO, the VxD's GET_INFO, 2026-11-01 |
| HWUNITS (0x1540) | `f30f00ff`: `(live ^ 0x030f00ff) & 0x03ff03ff == 0`, so the committed context program's unit mask matches. Bits 28-31 (UNK28, UNK29, VDEC, UNK31) are set and outside the generator's mask | `nvapeek`, 2026-11-01, and `nv50_core_check` reads it before any write |
| VRAM | 1 GiB GDDR3, 256-bit bus. PFB_MEM_AMOUNT 0x10020c = `40000000`, and `nv50tool info` reports 1024 MB, 1022 MB usable | nouveau boot log, `nvapeek`, `nv50tool info`, 2026-11-01 |
| PFB config after POST | 0x100200 = `01001000`, 0x100204 = `01559000` | `nvapeek`, `nv50tool info`, 2026-11-01 |
| Tag RAM (compression) | NV_PFB_COMP_MAX_TAG 0x100320 = `0xfbf`: 4032 cells, one per 64 KiB page in SINGLE mode, 252 MiB of compressible VRAM. Set by the hardware/VBIOS, read and never written by nouveau, nothing to initialise | ref/dumps after-3d and nouveau-fan dumps, `core/comptag.c` log line, 2026-11-10 |
| Reference clock | crystal 27 MHz (strap 0x101000 = `9f42949a`) | `nv50tool clocks`, 2026-11-09 |

### PCI resources

| BAR | Size | Type | Host address (reference host, 01:00.0) | Guest-physical (reference VM, 00:03.0) |
| --- | --- | --- | --- | --- |
| BAR0 (MMIO) | 16 MiB | 32-bit, non-prefetchable | `f6000000` | `fc000000` |
| BAR1 (VRAM aperture) | 256 MiB | 64-bit, prefetchable | `e0000000` | `e0000000` |
| BAR3 (instance memory aperture) | 32 MiB | 64-bit, non-prefetchable | `f4000000` | `fa000000` |
| BAR5 | 128 B | I/O | `e000` | |
| Expansion ROM | 128 KiB | | | |

(`lspci -vv`, 2026-11-01. The guest addresses from nv50core.vxd's PCI scan,
command register `0107`, interrupt line 11, 2026-11-01.) The VxD maps
BAR0, BAR1 and BAR3 with `_MapPhysToLinear`. Three load/unload cycles get
the same linear addresses.

### Under VFIO

- On the reference host the card is the only endpoint in its IOMMU group
  (group 2 = {root port 00:01.0, 01:00.0}, `/sys/kernel/iommu_groups`,
  2026-11-01).
- `reset_method` offers `bus` only: no FLR, as expected for a G92
  (2026-11-01). What a bus reset does: "POST and reset behaviour" below.
- The reference host's boot VGA is its iGPU (`boot_vga` 1 on 00:02.0, 0
  on 01:00.0, 2026-11-01).
- Interrupts are INTx (PCI 0x3C). In the VM VPICD virtualizes IRQ 11 as
  shareable and the VxD's handler claims it only when PMC_INTR shows a
  source (2026-11-02, `docs/hw/bringup.md` "Interrupts").

### PMC_ENABLE (0x200) in the states seen

| State | 0x200 | Evidence |
| --- | --- | --- |
| Never POSTed since power-on (UEFI host, nothing loaded) | `40030000` | `nv50tool info`, 2026-11-01 |
| After the VBIOS's own POST (option ROM in the VM, or the host's CSM) | `c0110111` | `nv50tool info`, VxD REG_PEEK, 2026-11-01 |
| nouveau running, also ours after `nv50_core_init` | `dff3d113` | `nvapeek`, `nv50tool init`, 2026-11-01 |

## Board variants

Two MSI GTS 250 1 GB boards run this driver. **Card A** sits in the test
PC (the bare-metal PC, `INSTALL.md`). Every measurement in these
documents dated before 2026-11-14 comes from it, taken in the reference
host. **Card B** was the reference host's card from 2026-11-14 to
2026-12-12, when a GeForce 8800 GT took its place ("The GeForce 8800 GT"
below). Same chip and board ID, a different VBIOS build and a different
memory setup:

| Item | Card A | Card B | Evidence (card B) |
| --- | --- | --- | --- |
| PCI ID, subsystem | `10de:0615` rev a2, MSI `1462:1543` | same | `lspci -nn`, sysfs |
| Placement in the reference host | 01:00.0, IOMMU group 2 with root port 00:01.0 | same | sysfs |
| BARs, ROM BAR | 16 / 256 / 32 MiB, I/O 128 B, ROM 128 KiB | same | `lspci -vv` |
| BOOT0, HWUNITS 0x1540, VRAM 0x10020c | `092a80a2`, `f30f00ff`, `40000000` | same | `nv50tool info`, `peek` |
| Strap 0x101000 | `9f42949a` (ramcfg group 6 of 8) | same | `nv50tool clocks`, `bios-trace` |
| Boot clocks, PLL registers | core 399.6, shader 810, memory 399.6 MHz. Registers: c040 `2c801c33`, mpll `90596400`/`00002505` | same, register for register | `nv50tool clocks` |
| VBIOS | 62.92.89.00.07, MSI part `MSINV154MS.460`, 119 blocks | **62.92.AF.00.0B**, MSI part `MSINV154MS.3B0`, dated 11/13/09, 121 blocks, checksum 0, no UEFI image (PCIR last-image bit) | `nv50tool rom`, nvbios |
| Top performance level | 760 / 1836 / 1150 MHz (core/shader/memory), 1.20 V, timing entry 16: a factory overclock | **675 / 1620 / 1000 MHz, 1.12 V, timing entry 18** | `nv50tool clocks --rom`, nvbios |
| Low level | 300 / 600 / 100 MHz, vdec 300 | 300 / 600 / 100 MHz, vdec 200 | same |
| VBIOS strap override (nvbios "Straps 0") | select `7ffe23ff` value `00009400` | select `7ffe23c3` value `00009418` | nvbios |
| DCB outputs | DVI-I x2: ANALOG OR 1 + TMDS OR 0 on I2C 0, ANALOG OR 2 + TMDS OR 1 on I2C 1 | same | nvbios |
| Connectors | DVI-I x2, plus COMPOSITE / S_VIDEO / RGB entries (no DCB TV output) | DVI-I x2 only | nvbios |
| GPIO | FAN_PWM 4, VID_0 5 (default 1), THERM_SHUTDOWN 8, SLI_SENSE_0 11, ATX_POWER_BAD_ALT 12, SLI_SENSE_1 14 | FAN_PWM 4, **VID_0 5 (default 0) and VID_1 6**, **FAN_TACH 7**, THERM_SHUTDOWN 8, SLI_SENSE_0 11 | nvbios |
| Init script table | 5 main scripts | 6 main scripts, and `bios-trace` walks 381 opcodes, none refused | `nv50tool bios-trace` |
| Memory controller after POST (under nouveau) | timing registers 0x100224-0x10023c, 0x1002c0-0x1002ec, refresh 0x100210 = `80003434`. Per-lane delays 0x100760-0x1008e0 trained, non-uniform | different timings, 0x100210 = `80004141`. The per-lane delays at uniform defaults (`11111111`, `00000000`, `44444444`, `22222222`): different memory chips or a different training scheme | ref/dumps/2026-11-01-after-modeset.txt vs 2026-11-14-newcard-nouveau-after-modeset.txt |
| PMC, PFIFO after nouveau's modeset | | identical to card A | same dumps |

All card B evidence 2026-11-14. Consequences:

- The driver runs both unchanged. Nothing here touches memory
  initialisation (the VBIOS owns it), and both boards boot at the same
  clocks, so 2D, 3D and display behave alike. Card B's results:
  `make hw-test` passes (fixtures 271, ff 63834 checks, nv50 3027 runs and
  24 linked draws, MSAA, compression, Z conversion, in 1 min 57 s), `nv50tool
  stress 120 1 1` ok (1748 rounds, 1478 verifies, injected faults
  recovered), and in the VM ddtest, d3dtest, d3dtest legacy, d3d8test,
  d3d8test fsaa and gammatest report 0 failures (2026-11-14).
- The two boards perform alike: 3DMark2001 SE gives **23323** on card B
  against 22961-22979 on card A, every test within 1-3 % (default
  benchmark, vsync off, quiet host, reference VM. Card A 2026-11-10, card
  B 2026-11-14 with a later build. The per-test figures are in
  `docs/history/benchmarks-2026-11.md`.)
- **An option ROM file handed to a VM must be the installed card's.**
  SeaBIOS runs it: card A's image on card B would run card A's init
  scripts and memory setup. Card A's image is kept as
  `vbios-62.92.89.00.07.rom`, which `test_bios` reads.
- Fan control (`core/therm.c`) works on card B (auto mode, 41 C, 35 %,
  2026-11-14). Card B's tachometer GPIO (7, FAN_TACH) is not read by the
  driver.
- A third G92 board, a GeForce 8800 GT, has no PWM fan on the GPU at
  all: "The 8800 GT's fan controller" under "Thermal and fan". Its other
  differences are in the next section.
- Whether a card arrives POSTed depends on the host firmware: with "Init
  Display First: PEG" the host's CSM runs the legacy ROM at boot (card B
  was POSTed after the host boot of 2026-11-14: PMC_ENABLE `c0110111`,
  VRAM and PTIMER live). With the iGPU first, card B is cold after a host
  reboot (`40030000`) and the VM POSTs it as it did card A ("POST and
  reset behaviour").

### The GeForce 8800 GT

A G92 with one of its eight TPCs fused off, on a board with NVIDIA's
own subsystem ID, in the reference host's PCIEX16 slot since 2026-12-12. Read over VFIO on
2026-12-12 (`nv50tool info`, `peek`, `clocks`, `disp-probe`, `vbe-fb`,
`rom`, `post`) and from the guest's PCI enumeration:

| Item | The 8800 GT | Against the GTS 250s |
| --- | --- | --- |
| PCI ID, subsystem | `10de:0611` rev a2, NVIDIA `10de:053c` | another device ID |
| Placement in the reference host | 01:00.0, IOMMU group 2 with root port 00:01.0 | the same slot |
| BARs | 16 / 256 / 32 MiB | the same |
| BOOT0 | `092880a2`, chipset 0x92 | `092a80a2` |
| HWUNITS 0x1540 | `f30f007f`: TPCs 0-6, 4 partitions, 2 MPs | `f30f00ff`. Its own context program (`docs/hw/ctxprog.md` "The programs and how one is chosen") |
| VRAM 0x10020c | `20000000`: 512 MiB, 510 MiB usable | 1 GiB |
| Tag RAM 0x100320 | `fbf`, 4032 cells | the same |
| Strap 0x101000 | `9f428486`, crystal 27 MHz | `9f42949a` |
| PFB config after POST | 0x100200 = `01001000`, 0x100204 = `01449000` | 0x100204 `01559000` |
| Boot clocks | core 399.6, shader 810, memory 499.5 MHz (mpll `90596400` / `00002504`) | memory 399.6 MHz: 25 % more memory bandwidth at boot |
| VBIOS | 62.92.12.00.04, 115 blocks = 58880 bytes, no UEFI image | 62.92.89.00.07, 62.92.AF.00.0B |
| Performance table | version 0x35, four 29-byte entries, one level: 600 / 1500 / 900 MHz, voltage id 69 | two levels in 30-byte entries |
| POST | `nv50tool post` runs 360 opcodes, none refused, with IO_RESTRICT_PROG and IO_RESTRICT_PLL2 (memory timings and a PLL chosen by a strap in CR88) | 432 opcodes on card A |
| DCB outputs | ANALOG or 2 and TMDS or 1 on I2C 0 (connector 0), ANALOG or 4 and TMDS or 2 on I2C 1 (connector 1), and TV or 1 (DCB 4) | the same four, no TV entry. The driver skips the TV output |
| Fan and sensor | an ADT7473 on I2C port 2 runs the fan, the GPU's sensor is off after POST | "The 8800 GT's fan controller" below |
| BAR3's VBE alias | BAR3 + 16 MiB is VRAM 0 at 6 of 6 offsets, before and after `init` | the same |

Consequences: `make hw-test` passes on the card with the counts of card
B's runs (testing.md 8.1). In the reference VM the option ROM file
`gts250.rom` is not passed to this card (its PCIR ID differs), so
SeaBIOS runs the card's own ROM. After the VM's POST the clock and PFB
configuration registers read as after `nv50tool post`.

**This VBIOS arms PTHERM's thermal protection so that it halves the
core clock from POST on, and the driver undoes it at init** ("The
halved core clock" below). With the driver's init the figures
(`shader-gpu bw`, the card on vfio-pci after `nv50tool init`,
2026-12-12) against card A's of 2026-11-10 to 2026-11-13 (`3d.md`
"Bandwidth and engine throughput", `2d.md`), at the same decoded core
and shader clocks:

| Operation | The 8800 GT | Card A |
| --- | --- | --- |
| 3D full-screen quads, block-linear, uncompressed | 1x 6176 / 2x 3157 / 4x 1593 / 8x 792 Mpixel/s, 24.7-25.5 GB/s | 1x 5835 / 2x 2890 / 4x 1430 / 8x 702, 22.5-23.3 GB/s |
| the same, 4x compressed colour | 6164 Mpixel/s | 5052 |
| 2D fill, block-linear / pitch-linear | 25.33 / 17.53 GB/s | 23.3 / 17.4 GB/s |
| 2D copy, block-linear (read and write) | 27.27 GB/s | |
| 1x Z32, uncompressed: Z reject | 5971 Mpixel/s | 5292 |
| 4x Z32, SINGLE compression: write / pass / reject | 1758 / 2879 / 6013 Mpixel/s | 1222 / 2053 / 4047 |

- The 1x fill is 97 % of 16 samples a clock at 399.6 MHz (6394) and
  24.7 GB/s of the 31.97 GB/s that 256 bits at the 499.5 MHz memory
  clock give. Card A's 5835 is 23.3 GB/s of its 25.57 at 399.6 MHz.
- 3DMark2001 SE's fill rate and high polygon count against card B's
  are in `docs/compat.md` "3DMark2001 SE".

#### The halved core clock

Read on 2026-12-12 with `nv50tool peek`, `clocks` and `clocks measure`
after a VM session, so after the card's own ROM ran in the guest's BIOS,
and compared with card A's registers in
`ref/dumps/2026-11-10-nouveau-fan.txt`. The names are envytools'
(`rnndb/pm/ptherm.xml` group `g84_therm`, `rnndb/io/pnvio.xml`,
`docs/hw/io/g80-gpio.rst`, `docs/hw/pm/ptherm.rst`).

| Register | The 8800 GT after POST | With the driver's init | Card A | Meaning |
| --- | --- | --- | --- | --- |
| FSRM_STATUS 0x20048 | `00011800` | `000000ff` | `000000ff` | bit 11 THERMAL_PROTECT_DIV_ACTIVE, bits 14:12 CUR_DIV = 1: the clock is divided by 2. `ff`: no divider |
| CTRL_1 0x20004 | `00000002` | the same | `00000000` | ENABLE_INPUT_1: thermal input 1 may slow the clock |
| FSRM_CFG_5 0x20074 | `10010000` | `00010000` | `00000000` | INPUT_1_DIV = 1 (by 2), and the read-only CURRENT_DIV, 1 (by 2) while the divider acts |
| CTRL_0 0x20000 | `0f400000` | `0b400000` | `0e2003ff` | INPUT_1_STATE (bit 26): the input asserted, after its polarity |
| PTHERM_INPUT 0xe1f4 | `0000002c` | `0000003c` | `0000002c` | NEG_1 (bit 4) is the input's polarity. STATE_1 (bit 5) is the line's level, high |
| GPIO_1 0xe108, line 9 | nibble `5`: an input that reads high | the same | | PTHERM's input 1 is GPIO line 9 on G84 to G94 |

- **Who arms it.** The 8800 GT's VBIOS: init script 4 (at 0xd557) is
  four writes, 0x20000 = 0, 0x20004 = 2, 0x20060 = `00010000` and
  0x20074 = `00010000`. The GTS 250s' scripts do not change 0x20004 and
  0x20074 (`nvbios` on the three images). The VBIOS's GPIO table gives
  line 9 to THERM_EVENT_DETECT (function 0x11, entry `e9 11 00 58`,
  log[0] 3 and log[1] 2), an input that is active low: the THERM line of
  the ADT7473 ("The 8800 GT's fan controller"), which envytools'
  `nvbios/bios.h` names as such an input. The GTS 250s' tables have no
  function 0x11.
- **Why it is active with a cool card.** The line reads high, its idle
  level, the GPU's sensor reads 56 C and the ADT7473 reports no
  temperature above a THERM limit (status 2, 0x42, bit 1 clear). PTHERM
  takes the high level as the event, because the input's polarity bit
  NEG_1 is clear. So the divider is on from POST on, whatever the
  temperature. nouveau writes none of these registers (no hit for
  0xe1f4, 0x20004 or 0x20074 in `nvkm/subdev/therm` and
  `nvkm/subdev/gpio`). What NVIDIA's driver writes there is not known.
- **What the driver does.** `core/therm.c` sets NEG_1 at init when the
  GPIO table has THERM_EVENT_DETECT as an active-low input on line 9,
  0x20004 enables input 1, NEG_1 is clear, STATE_1 reads the line high
  and 0x20048 shows the divider active: the 8800 GT's state after POST.
  It logs it once (`therm: GPIO 9 (THERM_EVENT_DETECT, active low) ...
  NEG_1 set, 0xe1f4 0000003c, 0x20048 000000ff, no divider`). A line
  that reads low there gets no write, since on a board whose line idles
  low NEG_1 would switch the divider on, and neither does a line without
  an active divider. If the divider is still active after the write, it
  has another cause: the driver puts 0xe1f4 back and logs a warning
  ("THE CORE CLOCK IS STILL DIVIDED ... put back"). The VxD does it at
  load, `nv50tool init` and `therm` do it too. Another line or level is
  logged and left alone, and a board without the entry sees no access
  to these registers (`test_therm` checks each case). On the 8800 GT
  after `nv50tool poke e1f4 2c`, `nv50tool init` logs "NEG_1 set ... no
  divider" and the 1x fill of `shader-gpu bw` is 6192-6256 Mpixel/s
  (2026-12-12). The driver changes neither the
  PLLs nor the divider's configuration: the core runs at the 399.6 MHz
  the VBIOS programs, its boot clock, as card A and card B do
  (`docs/history.md` 2026-11-09). The guest's POST in the reference VM
  leaves 0xe1f4 as it finds it: after `nv50tool init` the VxD logs "its
  polarity is already set", after `nv50tool poke e1f4 2c` it logs
  "NEG_1 set" (2026-12-12).
- **The temperatures at the undivided clock.** The GPU's sensor reads
  58-60 C through the 1 h stress test (`docs/testing.md` 8.1) and at
  most 73 C in 3DMark2001 SE (0x20400 read once a minute through QEMU's
  monitor), with the ADT7473 holding the fan at 30 % and 1720-1727 rpm
  in the stress test (2026-12-12).
- **The protection stays armed.** With NEG_1 set and line 9 driven low
  through 0xe108 (nibble `2`, an output at 0, for about 4 s), 0xe1f4
  reads `1c`, CTRL_0 `0f400000` and FSRM_STATUS `00011800`: the clock
  is halved while the line is low, as the ADT7473 pulls it above its
  THERM limit of 100 C on the GPU's diode. With the line released the
  divider goes again (`nv50tool poke` and `clocks`, 2026-12-12).
- **What the divider costs.** With it every uncompressed stream of
  `shader-gpu bw` stops near 3150-3200 Mpixel/s, 16 samples a clock at
  199.8 MHz (3197): 1x 3136 / 2x 1595 / 4x 798 / 8x 399 Mpixel/s
  (12.5-12.8 GB/s), 4x compressed colour 3123, Z reject 3173 Mpixel/s,
  2D fill 12.76 / 8.80 GB/s and 2D copy 20.86 GB/s. A blend halves the
  pixel rate where a Z read does not, so the limit counts samples, not
  bytes, and the 2D engine shares it. In 3DMark2001 SE the fill rate,
  the high polygon count and multi-texturing at 8 texels a pixel run at
  about half of card B's while the shader-bound tests do not. With
  NEG_1 set alone (`nv50tool poke e1f4 3c`) the 1x fill gives 6197
  Mpixel/s and the 2D fill 25.17 GB/s, the figures of the driver's init
  above (2026-12-12).
- **PCOUNTER shows the divider only under load.** Its cycle counters
  (0xa600 + 4 x domain over a timed window, envytools `nvatiming.c`
  `time_pcounter_nv84`) were read at idle with `nv50tool clocks
  measure` (0.5 s) and under load with `BW_PCOUNTER=1 shader-gpu bw`
  (each timed batch), 2026-12-12:

  | Domain | Idle, either way | Under load, divider on | Under load, divider off |
  | --- | --- | --- | --- |
  | core A, B, C | 199.8 MHz | 199.8 | 395.6-399.6 |
  | shader | 202.5 | 202.5 | 400.9-405.0 |
  | core D | 399.6 | 399.6 | 399.6 |
  | memory | 249.75 | 249.7-249.8 | 249.7-249.8 |
  | vdec | 199.8 | 199.8 | 199.8 |
  | host | 139.03 | 139.7-145.7 | 140.0-150.9 |

  So at idle core A, B and C count half of the core clock whether the
  divider acts or not, and the idle counts say nothing about it. Under
  load they count the clock the engines get. The shader counter counts
  half of the decoded 810 MHz at full speed, memory half of the decoded
  499.5 MHz in every state. Host counts 8 of 16 of its 277.78 MHz with
  HOST_CLK_GATING 0xc044 = 8, more while the engines work. The G92's
  post dividers divide by 1 (NVPLL_POST 0x4040, XTPLL_POST 0x4044,
  MPLL0_POST_A 0x4050 and MPLL2_POST_A 0x4060 `00010000`, SPLL_POST
  0x4070 0) and NVCLK_MUL 0xc04c is `10`, 16 of 16. The VBIOS's scripts
  ask for core 400, shader 800 and memory 400 or 500 MHz by the CR88
  strap (IO_RESTRICT_PLL2 in init scripts 6, 8 and 7).
- `nv50tool clocks` prints the four registers and says when a divider
  is active, since the PLL registers do not show it.

## The VBIOS

The tables below describe card A's image. Card B's differences are in
"Board variants" above.

### Image

| Item | Value |
| --- | --- |
| Version | 62.92.89.00.07 (MSI), date string 08/19/09 |
| Size | signature 55 aa, 119 blocks = 60928 bytes (nvbios: 0xee00), checksum 0 |
| PCIR | `10de:0615`, last image, code type x86. There is no UEFI image, which is why a UEFI host never POSTs the card |
| sha256 of the 64 KiB dump | `a05ecbcc6cc0240f7d0dbb39f949e1180ab0cc540b1da166c5c6a8c743f41f3c` |
| VBE | 3.00, OEM software revision 98.146 (= 0x62.0x92) |

Read with `nv50tool rom` (PROM through BAR0 over VFIO, without nouveau's
0x50 bit-0 step), 2026-11-01. `nv50tool bios-trace` on the card's PROM
walks the same instructions as on the ROM file (2026-11-08).

The image is not in the repository (decision of 2026-10-30, the decision
log in `docs/history.md`). Tests that need it take `NV50_TEST_ROM` and
skip without it. No listing of it is committed: `test_bios` makes the
nvbios listing of the init scripts from the ROM at test time
(`tools/gen/nvbios_fixture.py`, 2026-11-18), and the always-on listing
comparison runs on the synthetic ROM (`core/tests/bios/synthetic-scripts.txt`).
nouveau reads PROM (0x300000-0x30edff) in 15232 dword reads at bind, the
whole 60928-byte image. The trace
`ref/dumps/2026-11-01-nouveau-bind-warm.trace.xz` leaves those reads out
(a comment line marks where).

### Tables (DCB, I2C, display scripts, PLL limits)

| Table | Content | Evidence |
| --- | --- | --- |
| DCB 4.0 | entry 0 ANALOG, DAC1 (`or` mask 2), I2C 0, connector 0. Entry 1 TMDS, SOR0 (`or` 1), I2C 0, connector 0 (HDMI-capable). Entry 2 ANALOG, DAC2 (`or` 4), I2C 1, connector 1. Entry 3 TMDS, SOR1 (`or` 2), I2C 1, connector 1. Every entry offers both heads. `or` is a bitmask, and nvbios prints the index | nvbios, `nv50tool disp-probe`, 2026-11-01 and 2026-11-08 |
| Connectors | two DVI-I connectors. Connector 0 = "port 1" of the display policy = DVI-I-1 under nouveau. Connector 1 = "port 2" | `disp-probe`, 2026-11-08, `docs/display-policy.md` |
| I2C | port 0 = PNVIO location 0 (bit-bang at 0xe138), port 1 = location 1 (0xe150), the table's default port 2 = location 3 (0xe180) | `disp-probe`, `core/bios`, 2026-11-08 |
| Display script table | version 0x21. TMDS subtables 6/7 with scripts 0xb822/26/27 and clock-compare scripts of 3-6 ZM_REG each. DAC subtable 0 with empty scripts. The TMDS output's clock-compare entry clkcmp[1] is 0 (stage 3.0 has no script, "missing IEDT RSS 1") | nvbios, `disp-set`, 2026-11-08 |
| OnInt2 scripts | SOR0/TMDS (dcb 1) 0xb661: 31 opcodes, 19 register writes, among them 0x61c00c/10/14/18 and the 0x61c0e8/ec INIT_XLAT pairs from 0x21048. DAC2 (dcb 2) 0x11bb: 1 opcode, 0 writes | `disp-set`, 2026-11-08 |
| BIT A DAC test value | 497 (nouveau's default is 340), `nv50_bios_dactestval` | `disp-probe`, 2026-11-08 |
| Strap / ramcfg | strap 0x101000 = `9f42949a` selects ramcfg group 6 of 8 | `nv50tool bios-trace`, 2026-11-08 |
| PLL limits, VPLL | VCO1 250-500 MHz, input 4-14 MHz, N 20-255, M 1-2. VCO2 500-1000 MHz, input 27-75 MHz. P <= 6, reference 27 MHz | nvbios `-p pll`, `core/bios`, 2026-11-08 |
| PLL limits, others | MEMORY (0x4008), CORE (0x4028), SHADER (0x4020), VDEC (0x4030) and 0xe818 have `vco1.max_inputfreq = 0` ("inputfreq [14-0]MHz" in nvbios), so nouveau's `getMNP_double` finds no coefficients: only the VPLLs are computable | nvbios, `core/bios/README.md`, 2026-11-08 |
| Performance table | version 0x35, two levels: pstate 03 core 300 / shader 600 / memory 100 MHz (voltage id 5f) and pstate 0f 760 / 1836 / 1150 MHz (voltage id 78) | `nv50tool clocks`, 2026-11-09 |
| Fan table | PWM on GPIO 4 (PWM 0, not inverted, func 0x09 with param set), 2500 Hz, duty 27-100 %, linear from 60 C to 90 C, bump period 500 ms, slow-down period 2500 ms, critical 105 C | nvbios, `core/therm.c` through PROM, 2026-11-06 |

The PLL calculator (`nv04_pll_calc` port) with the VPLL limits gives
N1 34 M1 2 N2 17 M2 15 P 3 = 65025 kHz for 65000 kHz, i.e. 0x614104 =
`00020022` and 0x614108 = `300f0011`, the values nouveau left in
`ref/dumps/2026-11-01-after-modeset.txt` (`make test`, test_bios.c).

### Init scripts and POST (`core/bios/`)

- The ROM's init tables use 29 opcodes (`core/bios/README.md` lists
  them). A dry run of every script, subroutine and display script visits
  exactly the 533 instructions envytools' `nvbios -p scripts` lists, same
  offsets, same opcodes. The POST dry run (scripts 0-4, then the script at
  init table + 14, 0xddb2) walks 365 opcodes in nvbios's order. The whole
  POST executed against the fake card reaches 372 of the 533 instructions
  and refuses none (`make test`, 2026-11-08).
- `nv50tool post --force` on the card runs the whole POST: 432 opcodes,
  none refused, no timeout (2026-11-08). Script 0 begins with 0x200 = 0,
  i.e. every engine is reset.
- The four RAM_RESTRICT_PLL opcodes of script 0 (through SUB 7, 8, 6, 9:
  MPLL 1100 MHz, shader, core, vdec) end in "failed to prog pll" in
  nouveau and in our port: nouveau's POST of this card never reprograms
  those PLLs, and neither do we. The PFB register groups
  (RAM_RESTRICT_ZM_REG_GROUP) do execute.
- Script 0's ZM_I2C_BYTE at 0xca1a (I2C[0x80], address 0x6a, reg 0x80 =
  0x86 on the default port) sits under IO_CONDITION 4 right after
  ZM_CR C[0x8f] = 0, so it never executes. nouveau enables the I2C buses
  before the POST (`nvkm_i2c_preinit`), and the port does too.
- POST guard (nouveau's `devinit/nv50.c:96-103`): CR00 and CR1A both zero
  through the 0x601000 port mirror means "adaptor not initialised".
  Otherwise the scripts are only walked. `nv50tool post` honours it,
  `--force` overrides it.

### VRAM the VBIOS owns (CLAUDE.md rule 6)

- The first 256 KiB: the VGA planes, the font and the VBIOS's own EVO
  instance block (0x610010 = 1 at boot points at VRAM 0). A native
  desktop placed at VRAM 0 overwrote them. The native framebuffer sits at
  VRAM 1 MiB for that reason (2026-11-08, `docs/hw/display.md`).
- The last 1 MiB.
- nouveau does not read these from the card: `ram/ramnv50.c:546-547`
  hardcodes `rsvd_head` 256 KiB and `rsvd_tail` 1 MiB. Ours are the same
  (2026-11-01).
- The core's instance-memory carve-out sits right below the tail: 16 MiB
  at VRAM `0x3ef00000`, BAR3's lower half. BAR3's upper 16 MiB is the VBE
  alias of VRAM 0 (`nv50tool vbe-fb` on card B, `make hw-test`, LFBTEST on
  the test PC, 2026-11-15, `docs/hw/bringup.md` "Instance memory and the
  VRAM heap"). Until 2026-11-15 it was 32 MiB at `0x3df00000`.

### State the VBIOS leaves

- BARs: in the VBIOS's state BAR1 is a linear window (0x1708 = 0x170c =
  0) and 0x1700 (PRAMIN window) = `00003ff0` (VxD REG_PEEK in the VM,
  2026-11-01). A VBE mode set (0x118 with the keep-memory bit) leaves
  0x1700, 0x1708 and 0x170c as they are, also when our BAR VMs are
  already set up (0x1708/0x170c = `80000422`/`80000420`), so the VBIOS
  does not reprogram the BAR VMs on a mode set (one mode, one sample,
  2026-11-01).
- Display: the EVO and head state under a VBE desktop, the VBIOS's
  handover request and its VBE mode list are in `docs/hw/display.md`.
- Fan: period 4155, duty 3033 (73 %), 0xe100 = `0x5910` ("Thermal and
  fan" below).
- Clocks: the boot level, not the 3D level ("Clocks" below).

## POST and reset behaviour

| Fact | Evidence |
| --- | --- |
| A UEFI host with the iGPU as the first display does not POST the card (legacy x86 image only): VRAM size reads 0 (0x10020c = 0), PTIMER reads 0 and stands still, PMC_ENABLE `40030000`, PFB 0x100200-0x10020c all 0. `nv50tool info` still exits 0 in that state | `nv50tool info` after a host boot with nothing bound, 2026-11-01 |
| With "Init Display First: PEG" in the host firmware the host's CSM runs the legacy ROM at boot, a full POST: PMC_ENABLE `c0110111`, VRAM and PTIMER live before anything bound the card | `nv50tool info` after a host boot, card B, 2026-11-14 |
| The option ROM run by SeaBIOS in the VM (x-vga) POSTs it: afterwards PFB is exactly as nouveau sets it (`01001000`, `01559000`, `40000000`), PTIMER runs, PMC_ENABLE `c0110111` | `nv50tool info` after a VM run, 2026-11-01 |
| vfio-pci's secondary-bus reset (on every open and release of the device, and at every QEMU start and `system_reset`, 1.1 s each) **does not reset the GPU core**: PTIMER kept counting across resets (0x33356c29fa0 -> 0x33854ae0f80 = 21.4 s, the wall-clock interval), PMC_ENABLE stayed `dff3d113`, PFB 0x100200/04/0c unchanged. The POST state survives VFIO, so `reset_method` need not be cleared | kernel log (`vfio-pci 0000:01:00.0: resetting`, `unlocked secondary bus reset`), `nv50tool info`, 2026-11-01 and 2026-11-06 |
| Because the core survives, every VM start POSTs a card that still holds the last session's engine state, and every guest restart's VxD brings the engines up over the previous boot's state. Six restarts in a row with the GDI channel open work | VM restarts, 2026-11-02 |
| A card cold after a warm host reboot (nothing bound but vfio-pci, PMC_ENABLE `40030000`) comes up in the VM normally | card B, 2026-11-14 |
| The option ROM POSTs a warm card (POSTed before by firmware, nouveau or an earlier VM) as well as a cold one, provided nothing else answers the VGA I/O range (the iGPU's decode below the table) | QEMU trace, lspci during a run, 2026-11-01 (`docs/environment.md` has the procedure) |
| While stuck that way, the ROM makes progress (no single tight loop): bursts of ~250k VGA register reads (0x3cc, CR22, CR4B), BAR5-window accesses to PMC, PFB/PLL and PTIMER, then PDISPLAY 0x619xxx/0x61cxxx, DAC 1 (0x61a804/808/80c/868) and 0x619e48 | 40 s QEMU trace (x-no-mmap, vfio_region_*/vfio_vga_*), 2026-11-01 |
| After a VM session the VxD's BAR setup stays: 0x1704 = `4003fee0`, 0x1708 = `80000422`, 0x170c = `80000420` (BAR1 DMA object and BAR3 VM). Linux tools then read VRAM through the VxD's mappings (`vram-test`: 243712 mismatches). CR00/CR1A are set, so the POST guard rightly reports the card POSTed, and `post --force` does not help. `nv50_core_open` resets 0x1708/0x170c to 0 when set (as `nvkm_bar_fini`): `vram-test` 0 mismatches, `make hw-test` passes after a VM session without a host reboot | `nv50tool`, 2026-11-08 |
| After nouveau unbinds: 0x1708 = 0x170c = 0 (BAR1/BAR2 VM off, `bar/nv50.c:61/:81`), 0x1700 = `00003fd0`. nouveau's unbind logs `fifo: CACHE_ERROR - ch 1 [(udev-worker)] subc 4` for methods 0x0000 (data 0x74c1), 0x0180, 0x0184, 0x0188: its own kernel channel on its way out. The card then sits on vfio-pci in D0 | kernel log, `nvapeek`, 2026-11-01 |
| nouveau's bind after a VM session re-initialises the card for Linux: `make hw-test` passes `info` and `vram-test` (0 mismatches) without a host reboot | 2026-11-08 |
| A display engine wedged busy (0x610200 = `0x8f0d0008`) recovers through `nv50tool --force post` to the VBIOS's idle state (0x610200 = `0x48000008`, 0x610030 = 0, 0x610010 = 1). A native mode set after that completes but stays dark until the VBIOS's x86 display init (a VM start) has run (`docs/hw/display.md`) | 2026-11-08 |
| D3hot: the reference host boots with `vfio-pci.disable_idle_d3=1` so vfio-pci never powers the idle card down to D3hot. A precaution for the POST state, not a measured need: no D3hot transition has been observed or tested | `docs/environment.md`, decision of 2026-10-30 |

- **The iGPU's VGA I/O decode** (the row of the warm card above): with
  the host iGPU's I/O decode on (PCI COMMAND `0407`, and i915 reports
  "decodes=none" to the VGA arbiter, so the arbiter never turns it off),
  the ROM read Intel's values from 0x3c0-0x3df and looped (warm card
  with a monitor) or ran into empty memory (KVM "emulation failure" at
  EIP 0xa0000 / 0x9ffff). With the iGPU's I/O decode off (`setpci -s
  00:02.0 COMMAND=0406`) the same ROM finished and GRUB printed the mode
  list 12 s after start. `tools/vm/igpu-vga.sh` does this around every
  VM run.

## Clocks

`nv50tool clocks` (read only, `core/clk.c` is nouveau's `nv50_clk_read`
for 0x92, the levels from `bios/perf.c nvbios_perfEp`, and `test_clk`
checks the decode against values worked by hand), card A on vfio-pci
after VM sessions, 2026-11-09:

| Clock | Registers | MHz |
| --- | --- | --- |
| crystal | strap `9f42949a` | 27 |
| reference PLL | 0xe81c = `00032001` | 108 |
| (0xc040) | `2c801c33` | |
| core (nvpll) | 0x4028 `80010000` / `00002505` | **399.6** |
| shader (spll) | 0x4020 `80010000` / `00001e02` | **810.0** |
| memory (mpll) | 0x4008 `90596400` / `00002505` | **399.6** |
| vdec / host / dom6 | | 199.8 / 277.78 / 416.67 |

- These are the VBIOS's boot clocks. Its 3D level (pstate 0f), which
  NVIDIA's driver selects, differs per board: 760 / 1836 / 1150 MHz in
  card A's VBIOS (a factory overclock) and 675 / 1620 / 1000 MHz in card
  B's ("Board variants", both read from the ROM's performance table).
  738 / 1836 / 1100 MHz is NVIDIA's published specification of the
  GeForce GTS 250 reference design, in neither VBIOS and not measured
  here. At boot clocks the GPU runs at 53 % of
  card A's 3D core clock, 44 % of the shader clock and 35 % of the memory
  clock.
- Memory bandwidth at the boot clock: 256 bit at 399.6 MHz GDDR3 =
  25.57 GB/s peak. The measured 2D and 3D fill rates sit at 22.5-23.3 GB/s
  (`docs/hw/3d.md` "Bandwidth"). At the 3D level it would be about 70 GB/s.
- **The driver keeps the card at its boot clocks** (compatibility and
  stability first. Reclocking, GDDR3 memory above all, is out of scope:
  decision of 2026-11-09 in `docs/history.md`.) nouveau does not reclock
  a G92 either (`g84_clk_new` allows it from 0x94). The perf table and
  the PDAEMON registers are not decoded beyond the levels above.
- `nv50tool clocks` and the VxD's CLOCKS_GET report them, and the HAL's
  profile summary prints them.

## Thermal and fan

### What the VBIOS does

- The fan PWM is PWM 0 on GPIO 4: 0xe100 = `0x5910` (GPIO 4 in PWM mode,
  bit 4, and bit 20 clear), divisor 0xe114, duty 0xe118 with bit 31 as the
  write trigger (it reads back clear). nouveau's `therm/nv50.c`, rnndb
  `io/pnvio.xml` `GPIO_MODE_0`, `PWM[].DIVISOR/DUTY`.
- After POST: period 4155, duty 3033 = 73 %, fixed. Nothing under Win98
  changes it but `core/therm.c` (QEMU `xp` on BAR0 0xe114/0xe118,
  2026-11-06). Rounded, 3033 of 4155 is 73 %, and nouveau truncates it to 72.
- The temperature sensor is 0x20400 in raw degrees, valid when fuse
  0x1a8 = 1 (nouveau `g84.c:30-38`).

### Measured temperatures

| Condition | Temperature | Evidence |
| --- | --- | --- |
| idle, fan at the VBIOS's 73 % | 41-44 C | VxD log, 2026-11-06 |
| 3DMark2000 at 73 % | 41-42 C | VxD log, 2026-11-06 |
| driver's curve: 72 % -> 27 % | in 40 s at 43 C (500 ms ticks) | serial log "therm:" lines, QEMU `xp` every 20 s, 2026-11-06 |
| full 3DMark2000 run at 27 % | peak 48 C, below the curve's 60 C start | same |
| boot under the driver | 27 % reached at 39 C | VM, 2026-11-09 |
| under nouveau, AUTO | 48 C (0x20400 = 0x30), hwmon `temp1` 48 C | 2026-11-09 |

### What the driver does (`core/therm.c`)

- It runs the VBIOS's linear fan mode: 27-100 % over 60-90 C, 3 % steps
  at the VBIOS's bump (500 ms) and slow-down (2500 ms) periods, 100 % at
  and above 90 C, 100 % when the sensor cannot be read. A failed timer
  re-arm or an unload leaves the fan at maximum duty (`nv50_therm_safe`).
- It keeps the PWM period it finds (4155 after POST) and computes the
  duty with nouveau's rounding.
- Modes (VM, 2026-11-09): **auto** (the curve: boot logs `therm: ... 73 %
  now`, `fan mode auto`, then 27 % at 39 C), **fixed N** (a floor under
  the curve, raised to the VBIOS's 27 % minimum: `nvset fan fixed 40` ->
  `fan 40 % (target 40 %, fixed 40 %, reached)`, and over VFIO `fixed 40`
  steps 27 -> 40 % in 2.5 s, duty 0x67e of 4155), **do not control** (the
  PWM put back as the VBIOS left it and never touched again: `do not
  control: ... 73 % (period 4155, duty 3033), not driven from now on`,
  and `nvset fan auto` returns to 27 %).
- It does not drive the VBIOS's trip-point tables (they stay as the VBIOS
  set them) and does not program the hardware thermal alarms nouveau sets
  (0x20480/0x204c0/0x204c4/0x20414): they raise PBUS interrupts the core
  has no handler for. The polled curve goes to 100 % from 90 C instead.
- The fan tick logs its worst lateness of each minute when it reaches
  5 ms (`therm: tick: up to N ms late`, `vxd/main.c`, 2026-11-18). On the
  test PC the time stamps of a session with five DOS boxes show 3 ms of
  drift a minute on the desktop and 16 to 26 ms in a DOS box, no single
  gap (2026-11-18).

### Diff against nouveau (rule 5, 2026-11-09)

Card bound to nouveau (`switch-gpu.sh nouveau`, host kernel 7.0), read
with `nvapeek` and hwmon. The dump is `ref/dumps/2026-11-10-nouveau-fan.txt`
(the usual ranges plus PNVIO 0xe000-0xefff and PTHERM 0x20000-0x20fff).

| | nouveau | ours (`nv50tool therm auto\|fixed N\|vbios [s]` over VFIO) |
| --- | --- | --- |
| PWM period (0xe114) | computes `pwm_clock / pwm_freq` and writes **4166** (0x1046): 0x410c = 2, 0xc040 = `0x2c801c33` bit 23 -> 100 MHz >> 2 x 10 / 24 / 2500 Hz | keeps what it finds: **4155** after POST (4166 when nouveau wrote it before) |
| duty formula | `(divs x percent + 99) / 100`, written with bit 31 | the same: 27 % = 0x462 of 4155 (1122), 0x465 of 4166 (1125, nouveau's own value) |
| duty values seen | 48 % = 2000 (0x7d0), 33 % = 1375 (0x55f), 27 % = 1125 (0x465) | 27 % = `0x80000462` at 44 C |
| 0xe100 | `0x5910` unchanged | unchanged |
| step rate down | 73 -> 48 -> 33 -> 27 % within 10 s: its 1 s therm poll calls `nvkm_fan_update` each time, so the VBIOS's 2500 ms slow-down does not hold | 3 % per 2.5 s |
| first bind on our 27 % | reads 27 %, AUTO target at 48 C, writes nothing (the duty already matches). In hwmon: pwm1 27, pwm1_enable 2 (AUTO), pwm1_min 27, max 100 | |
| thermal alarms | 0x20480 = 0x6e (110 C shutdown), 0x204c0 = 0x69 (105 C critical), 0x204c4 = 0x5a (90 C fan boost), 0x20414 = 0x5f (95 C downclock). In hwmon: auto_point1 90 C, max 95, crit 105, emergency 110 | **not programmed** (they raise PBUS interrupts we do not handle). The polled curve goes to 100 % from 90 C |

The only difference is the period: 0.3 % of the frequency, no difference
in duty. After the checks the card was put back at the VBIOS's power-on
values (period 4155, duty 3033) with `nv50tool poke`.

### The 8800 GT's fan controller

A GeForce 8800 GT (`10de:0611`, BOOT0 `092880a2`, 512 MiB, VBIOS
62.92.12.00.04) in the reference host cools itself in another way than
the GTS 250s. The GPU's PWM drives no fan. An ADT7473, a fan controller
and temperature monitor from Analog Devices, sits on the board and runs
the fan by itself from a diode in the GPU. All of this was read on
2026-12-12 with `nv50tool fanctl` and `nv50tool i2c` over VFIO, the ROM
with `nv50tool rom`.

**What the VBIOS says.**

| Table | Content |
| --- | --- |
| Thermal table (BIT 'P' + 12, at 0xd61d, version 0x23) | entries 01 = `1060` (sensor offset 8), 45 = `0003`, 00, 02 = `0080`, 04 = `4645` (critical 100 C, hysteresis 5). No fan entry: no duty range (22), no linear range (46), no trip point (24), no PWM frequency (26) |
| GPIO table | no fan function (0x09). Lines: 0 and 1 hotplug (07, 08), 5 and 6 VID (04, 05), 9 function 0x11, 11 function 0x40, 12 power alert (4c), 0 function 0x42 |
| External-device table (DCB + 18, at 0xad02, version 0x40) | type 0x70 (ADT7473, nouveau `bios/extdev.h`) at 8-bit address 0x5c, 7-bit 0x2e, primary port. Type 0x41 at 0xe0, 7-bit 0x70 |
| I2C table | ports 0 (0xe138) and 1 (0xe150) carry the two DVI connectors' DDC. Port 2 (0xe180) is the primary port (header byte 4 = 2) and no output uses it |
| Init script 0 | `SUB_DIRECT 0xd66d` at 0xc47b. The script there is one ZM_I2C_BYTE: 29 registers written to 0x2e on the primary port |

So `core/therm.c` finds no PWM fan and leaves this card's fan alone
(`therm: no PWM fan in linear mode in the VBIOS`), which is right: the
PWM registers 0xe114 and 0xe118 read `00000001` and `00000000`.

**The chip.** It answers at 0x2e on port 2 and nowhere else among the
addresses nouveau's `therm/ic.c` probes (0x18-0x1a, 0x29-0x2e,
0x4c-0x4e on all three ports). Device ID (0x3d) `73`, company ID (0x3e)
`41`, revision (0x3f) `69`: an ADT7473 as Linux `drivers/hwmon/adt7475.c`
detects it. That driver is the register reference used here.

**What the VBIOS's script writes**, and the chip reads back the same
after `nv50tool post`:

| Register | Value | Meaning (adt7475.c) |
| --- | --- | --- |
| 0x7c configuration 5 | `30` | bit 0 clear: temperatures are stored with an offset of 64 |
| 0x40 configuration 1 | `45` | bit 0: monitoring runs |
| 0x5c PWM1 configuration | `02` | bits 7:5 = 0: automatic, steered by the remote 1 diode. Not inverted |
| 0x64 PWM1 minimum | `4c` | 76 of 255: 30 % |
| 0x67 remote 1 Tmin | `8a` | 74 C: the fan stays at the minimum below it |
| 0x5f remote 1 range, PWM frequency | `c8` | range code 12: 32 C from Tmin to full duty for a 33 % minimum |
| 0x38 PWM1 maximum | `ff` (not written, the chip's own) | 100 % |
| 0x6a remote 1 THERM limit | `a4` | 100 C, the thermal table's critical temperature. The chip runs its fans at full speed above it |
| 0x78 configuration 3, 0x7d configuration 4 | `1e`, `01` | THERM is switched on (`CONFIG3_THERM`, `CONFIG4_THERM`) |
| 0x5d, 0x5e PWM2, PWM3 | `60`, `80` | full speed and off: no fan there (their tachometers read `ffff`) |
| 0x4e-0x53 temperature limits | `90 a4`, `54 7c`, `90 a9` | remote 1 80 to 100 C, local 20 to 60 C, remote 2 80 to 105 C |
| 0x33, 0x34, 0x36 | `9a`, `62`, `20` | not in adt7475.c. The data sheet's map names them the remote 1 and local operating points (90 C, 34 C) and the dynamic Tmin control: read these three names as unverified |
| 0x58/59, 0x62, 0x68, 0x6c, 0x6d, 0x74, 0x75, 0x7b | `8000`, `20`, `64`, `c8`, `24`, `cf`, `ff`, `57` | tachometer 3 minimum, acoustics, local Tmin 36 C, remote 2 THERM 136 C, hysteresis, the two interrupt masks, a register adt7475.c does not name |

**What it means for the fan.**

- A card nobody has POSTed has a chip nobody has programmed. The VBIOS's
  script is the only thing that takes PWM1 out of the chip's power-on
  mode, and adt7475.c calls behaviour 3 of the three mode bits "run at
  full speed". The reference host boots with its iGPU first and runs no
  option ROM for the card (`CR00` and `CR1A` read 0, VRAM 0 MB), so the
  fan is loud there from power-on until a POST. The power-on register
  values were not read, since `nv50tool post` had run before the first
  look at the chip.
- `nv50tool post` quiets it, because it runs init script 0 and with it
  the script at 0xd66d. `nv50tool fanctl vbios` runs that script alone
  through the interpreter's write window (only the I2C port's register
  is written), for a card you do not want to POST. Run on the POSTed
  card it leaves every configuration register as it was.
- In a VM the guest's BIOS runs the option ROM, and on a PC the PC's
  BIOS does, so under Windows 98 the chip is in its automatic mode
  before the driver loads. The driver writes nothing to it.
- The chip needs no driver once programmed. It measures the GPU's diode
  itself and keeps regulating when the driver, the VM or the host's
  tools are gone, and its THERM limit stays armed.

**Measured** (the card POSTed and idle on vfio-pci, no display engine
running, 2026-12-12, `nv50tool fanctl 180`, 90 samples, 22 minutes
after the POST):

| Item | Value |
| --- | --- |
| PWM1 duty | 76 of 255, 30 %, the minimum, for the whole run |
| Fan speed (TACH1, 0x28/0x29) | 1700 to 1705 rpm |
| Remote 1 (the GPU's diode) | 50.75 to 51.25 C, 23 C below Tmin |
| Local (the chip, on the board) | 44.5 to 45.0 C |
| Remote 2 | the same as remote 1 within 0.25 C |
| The GPU's own sensor, 0x20400 | 55 C, once switched on (below) |
| Status 1, status 2 (0x41, 0x42) | `d0`, `10`: remote 1 and remote 2 outside their limits (they are below the 80 C low limits) and tachometer 3 below its minimum (no third fan) |

- **The GPU's own sensor is off after this VBIOS's POST.** 0x20400
  reads 0 while 0x2000c is `00009c43`. Fuse 0x1a8 reads 1, so nouveau's
  `g84_sensor_setup` applies: it clears bits 1:0 of 0x2000c, and with
  `00009c40` written (`nv50tool poke`) the sensor reads the values in
  the table. 0x20008 is `c0083718` and needs no change. `core/therm.c`
  makes nouveau's two writes at init when the sensor reads 0 with those
  bits set, and only then (`therm: the sensor was off ... 55 C`,
  `nv50tool therm` on the card with 0x2000c put back to `00009c43`).
  The GTS 250s come out of POST with the sensor running and get no
  write.
- The sensor reads 4 C above the chip's remote 1. The thermal
  table's sensor entry gives an offset of 8 (nouveau reports it as the
  chip's "temp offset").
- **Read the two extended-resolution registers (0x76, 0x77) before the
  readings.** After a read of 0x77 the chip holds the temperature
  registers still until they are read, so a plain walk from 0x20 to 0x7f
  returns the temperatures of the walk before. `nv50_adt7473_read`
  follows adt7475.c's order.

## MMIO quirks

- **Reads in PFB 0x100000-0x100fff can raise PBUS MMIO read faults**
  (0x1100 bit 3). Reading nv50tool's dump ranges under nouveau logged
  `bus: MMIO read of ... FAULT at 1000xx` (`bus/nv50.c:63`, rate-limited
  to 10 lines) at 0x100010, 0x100044-0x100064, 0x100050, 0x100060,
  0x100070, 0x10008c, 0x100094, 0x1000a4, 0x1000bc, 0x1000d0, 0x1000e8,
  0x100100 over two runs. The log is a sample: the handler reports the
  address latched in 0x9084 (`NV_PTIMER_MMIO_FAULT_ADDRESS`) when it runs.
  A faulting read returns 0, nouveau acks 0x1100 bit 3 (`bus/nv50.c:68`),
  and kmscube ran normally afterwards. All 38912 registers of the ranges
  read without an nva error (`nvapeek`, 2026-11-01). Over VFIO nobody
  acks the interrupt, so reading 0x9084 after each register would give
  the full set.
- A register read through the VxD (REG_PEEK) costs 1.35 us in the VM
  (2026-11-02). A CPU read of VRAM through BAR1 is one uncached bus
  read, whatever its width: about 1.3 us per 32-bit read under VFIO in
  gdibench, about 3 MB/s (VM, 2026-11-02), and about 0.82 us a read,
  byte and dword alike, in gl/'s read-backs without its read-back
  buffer, in the VM and on the Linux host (131072 reads of 256 x 256
  depths in 108 ms, 262144 byte reads of 256 x 256 colours in 215 ms,
  measured with `gltest readspeed` and `build/gl-gpu readspeed`, card B,
  2026-11-29 and 2026-11-30. The timings are in `gl/design.md`
  section 11.) gl/ reads back through system memory for that reason
  (`gl/design.md` section 3, `docs/hw/3d.md` "Bandwidth").
- The display engine's VGA CRTC mirror (0x619400 + index) takes byte
  writes only as part of a dword, clobbering the dword's other three
  registers: `docs/hw/display.md`.
- The PFIFO channel control area takes 32-bit accesses only. Two 16-bit
  stores to IB_PUT hang the pusher: `docs/hw/bringup.md`.

## BAR1 write-combining

- **BAR1.** Windows 98's MTRR.VXD (VxD 004Ah,
  `MTRRSetPhysicalCacheTypeRange` FRAMEBUFFERCACHED, as display drivers
  use it) answers STATUS_NOT_SUPPORTED (`c00000bb`) in the reference VM
  (2026-11-02, QEMU's `pentium3` CPU model on an Intel host). On the test
  PC it takes BAR1's range (`bar1: write-combining through MTRR.VXD`,
  2026-11-19). Where it refuses, nv50core.vxd sets PAT entry 4 to WC and
  bit 7 (PAT) in BAR1's 4 KB PTEs, after checking that each PTE maps
  BAR1's physical page (page directory through CR3 and
  `_MapPhysToLinear`). The PAT MSR read `0007010600070106` before (entry
  1 already WC, not the reset value WT) (VM, 2026-11-02).
- Effect (gdibench at 1024x768x32, the DIB engine drawing, VM): CPU writes
  into VRAM rise from about 100 MB/s to about 2.9 GB/s (a 512x512 fill
  10.3 ms -> 360 us, 726 Mpix/s), and reads stay uncached (about 3 MB/s)
  (2026-11-02). Details per operation: `docs/hw/2d.md`.
- **On the Linux host BAR1 stays uncached**: vfio-pci maps a BAR
  uncached, so every CPU store is a bus write of its own, about 40 ns
  whatever its width: 16-byte stores (glibc's memcpy loop) about 400
  MB/s, byte stores about 25 MB/s, and `rep movsb`, which moves a byte at
  a time on uncached memory, 25 MB/s (`build/gl-gpu texspeed`'s uploads
  through the vertex ring, reference host, card B, 2026-11-28). glibc's
  memcpy takes `rep movsb` above 2048 bytes up to 1.125 MiB on the
  reference host's CPU, memset `rep stosb` above 2048 bytes (`ld.so
  --list-diagnostics`: `rep_movsb_threshold` 0x800,
  `rep_movsb_stop_threshold` 0x120000, `rep_stosb_threshold` 0x800,
  glibc 2.43), so `build/gl-gpu` runs itself with both thresholds out of
  reach (`tools/linux/gl-gpu/gl_gpu.c` `uncached_copies`). The guest's
  write-combined BAR1 takes the same uploads at several times that
  speed (`gltest texspeed`, `gl/design.md` 11).
- **The VBE modes' linear framebuffer is not in BAR1** but at BAR3 +
  16 MiB (`docs/hw/display.md` "Framebuffer address"), which a DOS
  program maps itself. The VxD asks MTRR.VXD for
  write-combining over BAR3's upper 16 MiB as well (`core/os/win9x_vxd.c`
  `lfb_write_combine`, `LfbWC` 0 in the settings key turns it off) and
  logs the CPU's MTRRs. MTRR.VXD refuses this range in the VM (the VM's
  MTRRs: 8 variable ranges, default type 6, range 0 uncached from
  `80000000`) and on the test PC (`c0000001`). The firmware's MTRRs
  there, default type uncached: 0 to 2 GiB, 2 to 3 GiB and 3 to 3.5 GiB
  write-back. The range `e0000000`-`efffffff` write-combining (BAR1,
  MTRR.VXD's). The range `f0000000`-`ffffffff` write-back and the same
  range again uncached (uncached wins). The ranges 4 to 4.5 GiB
  write-back and `118000000`-`11fffffff` uncached. BAR3 lies under the
  uncached range, and no range can be added over it (the VxD's `mtrr:`
  log, test PC, 2026-11-19). So the VxD falls back to
  PAT on its own mapping of those 16 MiB, which is the mapping a DOS
  program gets (`bar3: ... write-combining through PAT entry 4 (...), 4096
  pages`). PAT write-combining holds under an uncached MTRR.
- Effect on the VBE framebuffer (rows fifty times faster, columns as
  slow as uncached) and on a DOS game: `docs/hw/display.md` "The VBE
  framebuffer's caching".
- vmdisp9x's vesamini logged "MTRR write-combining over the LFB" in the
  reference VM (2026-11-01), while MTRR.VXD refuses there. How it did is
  not checked ("Not understood").

## nouveau reference material (rule 5)

| File (`ref/dumps/`) | What |
| --- | --- |
| `2026-11-01-after-modeset.txt` | `nvapeek` after nouveau set 1024x768 on the analog monitor (card A) |
| `2026-11-01-after-3d.txt` | after `kmscube -D /dev/dri/card1` (Mesa 26.0.8, renderer "NV92", OpenGL ES 3.0, the cube on the analog output). Against after-modeset: 600 PGRAPH, 135 PDISPLAY, 5 PFIFO, 5 PTIMER, 2 PBUS, 1 PFB registers differ |
| `2026-11-01-nouveau-bind-warm.trace.xz` | complete mmiotrace of nouveau binding a warm card plus kmscube, with phase marks (2066279 events, 0 overrun, 0 dropped), and `docs/hw/bringup.md` compares against it |
| `2026-11-01-vbe-modes.txt` | the VBE mode list (GRUB `videoinfo`) |
| `2026-11-08-nouveau-dac-clone.txt` | nouveau driving DAC2 from head 1 at 1920x1200 |
| `2026-11-08-nouveau-tmds.txt` | nouveau driving TMDS to the capture device at 1080p60 (cited by `core/tests/test_disp.c` and `docs/hw/display.md`), with its `.raw` |
| `2026-11-08-ms2130-edid.bin`, `2026-11-08-ev2436w-edid.bin` | the EDIDs of the capture device and of the analog monitor |
| `2026-11-10-nouveau-fan.txt` | nouveau driving the fan, PNVIO and PTHERM included |
| `2026-11-14-newcard-fresh-vfio.txt` | `nv50tool dump` of card B on vfio-pci as it arrived |
| `2026-11-14-newcard-nouveau-after-modeset.txt` | card B after nouveau's modeset ("Board variants") |

## Not understood

- **Which addresses raise a PBUS MMIO read fault.** Only a rate-limited
  sample is known ("MMIO quirks"). Reading 0x9084 after each register
  over VFIO would give the full set. What `nv50tool dump`
  does about them is in `docs/open-points.md`.
- **Garbled output from the VM's POST of card A with the host's iGPU as
  the primary display after a cold boot** (on the capture device and on
  the monitor, DVI and VGA). Clean with the host firmware set to "Init
  Display First: PEG" (2026-11-06). Card B with the iGPU first after a
  warm host reboot: clean (2026-11-14), after a power-off not tried.
  Every VM start bus-resets the card and the ROM re-POSTs it, so the
  setting can only matter through what the host firmware does to the
  card before the VM starts.
- **A card nouveau never touched since power-on under vfio's bus reset**
  after a power-off (not a warm reboot) is not observed.
- **D3hot** is never observed. The precaution above stays.
- **MTRR.VXD in the VM**: why it refuses BAR1 there (`c00000bb`), and how
  vesamini got write-combining over the LFB while it refuses. Whether
  guest MTRRs take effect at all under nested paging is not checked.
