# More Tesla cards, without having them

**Status: in part done, roadmap item 2.** The card-information package
(`tools/cardinfo/README.md`) and the try package are in the kit, and the
GeForce 9800 GT is confirmed. The other cards are open. Here you find
how W98NV50 can add graphics cards nobody of us owns: the other G92
boards, the GeForce 9800 GT first, then the other chips of the Tesla
generation. It holds what is true today, a card-information package that
a card's owner produces, and the steps with their exit criteria.
Sources: the repository, `ref/` (nouveau at the pinned commit,
envytools, Mesa), `/usr/share/misc/pci.ids` (2026.02.12) and the host
tools run on the three VBIOS images we own (2026-12-14).

**In short.** nouveau describes the chips, not the boards: a board's
facts come from its VBIOS and a few registers (section 1.4). The tool
that collects them is a 32-bit DOS program (section 3.4). The 9800 GT is a
G92 with 7 TPCs. Step C1 puts nouveau's context-program generator into
the core, which then generates the program for the card's own unit mask
at start, as nouveau does: a board with a new mask needs a run on a
card that confirms it, not a program of its own (section 5). G84 and
G86 are nearer than G94: nouveau runs them with the G92's code in every
part but PCI (section 4).

## 1. The other G92 boards, the 9800 GT first

### 1.1 What is per chip and what per board

| Item | Set by | Where the driver gets it |
| --- | --- | --- |
| Engine code paths (FIFO, MMU, BAR, PGRAPH init, display class, clock reading) | the chipset, BOOT0 bits 28:20 | nouveau's chipset table (`nvkm/engine/device/base.c`), ported for 0x92 |
| Context program | the chipset and the unit mask 0x1540 | generated at the card check by the core's port of nouveau's generator, for the live chipset and mask ([../hw/ctxprog.md](../hw/ctxprog.md) "The generator in the core") |
| POST, memory timings | the board | the VBIOS's init scripts, run by the PC's BIOS before Windows |
| Outputs, connectors, I2C ports, hotplug lines | the board | the VBIOS's DCB 4.0, connector, I2C and GPIO tables (`core/disp`) |
| Output scripts at a mode set | the board | the VBIOS's display script table, run by the supervisor |
| Clocks and performance levels | the board | the PLLs as the POST left them, the VBIOS's perf table (`core/clk.c`, read only) |
| Fan and thermal | the board | the VBIOS's thermal, fan, GPIO and external-device tables, PTHERM as the scripts left it (`core/therm.c`) |
| VRAM size, type, partitions | the board | 0x10020c, 0x100714, 0x1540 bits 23:16 (`core/bar.c`) |
| Crystal, ramcfg | the board | the strap 0x101000 |
| PCI ID, subsystem, name | the board | config space, `drv16/nv50.inf` and the kit's second INF, the names in `core/board.c` |
| BAR sizes, the VBE framebuffer's address | the chip and the VBIOS | config space, VBE 4F01h. BAR3 + 16 MiB on the G92 ([../hw/basics.md](../hw/basics.md) "PCI resources") |

### 1.2 The G92 PCI IDs

Models from pci.ids and nouveau's `device/pci.c`. Shaders and bus width
are the makers' specifications, 16 shaders a TPC and 64 bits a memory
partition. The card's 0x1540 decides.

The core generates every board's context program. The column says
whether its mask is likely a confirmed one ([../hw/ctxprog.md](../hw/ctxprog.md)
"Confirmed masks").

| ID | Model | TPCs, partitions | Context program | Scope |
| --- | --- | --- | --- | --- |
| 0600 | 8800 GTS 512 | 8, 4 | the GTS 250's mask, confirmed | yes |
| 0601, 0605, 0614, 0414 | 9800 GT | 7, 4 | the 8800 GT's mask if TPC 7 is the one off, else a new mask | yes, first |
| 0602 | 8800 GT (some boards) | 7, 4 | as the 9800 GT | yes |
| 0607 | GTS 240 (OEM) | 7, 4 | as the 9800 GT | yes |
| 0612, 0613 | 9800 GTX, 9800 GTX+ | 8, 4 | the GTS 250's mask, confirmed | yes |
| 0606, 060d | 8800 GS | 6, 3 | a new mask | yes |
| 0610 | 9600 GSO (the G92 one) | 6, 3 | a new mask | yes |
| 0603, 0410, 0418 | GT 230 OEM, GT 330, GT 330 OEM | 6 or 7 | the report tells the mask | yes, OEM |
| 0611, 0615 | 8800 GT, GTS 250 | 7 and 8, 4 | confirmed | supported |
| 0604, 0619 | 9800 GX2, Quadro FX 4700 X2 | two GPUs | | later: which GPU drives the outputs |
| 061a, 061b | Quadro FX 3700, VX 200 | | the report tells the mask | low priority |
| 0608, 0609, 060a-060c, 060f, 0617, 0618, 061c-061f | mobile and mobile Quadro | | | no: LVDS panels, the VBIOS in the laptop's BIOS |

A "9800 GT" is not always a G92: 10de:0620 is a G94 board of that
name. BOOT0 tells the chips apart.

### 1.3 What differs between boards of one ID

- **The unit mask** (which TPC is off), VRAM from 256 MiB to 2 GiB (the
  core has run with 512 MiB and 1 GiB), the VBIOS by maker and version.
- **The fan**: a PWM fan in the VBIOS's table (a linear curve or trip
  points, the driver runs both), or a chip on I2C (the 8800 GT's
  ADT7473 or another of nouveau's `therm/ic.c`), and PTHERM inputs the
  scripts arm ([../hw/8800gt.md](../hw/8800gt.md) "The halved core
  clock").
- **Connectors**: two DVI-I, DVI with VGA and HDMI (a TMDS output, run
  without infoframes), rarely DisplayPort (skipped like TV).
- **G92 and G92b** report chipset 0x92 and differ in BOOT0's low bits
  (`092880a2`, `092a80a2`). No code path differs, in nouveau or here.

### 1.4 Idea 1: "replicate from nouveau's sources"

nouveau holds per-chipset code and reads every board fact from the
VBIOS and the card when it runs. Its per-board knowledge in the NV50
family is board names by subsystem ID (`nvkm/engine/device/pci.c`)
and three DCB fixups by subsystem ID (`nouveau_bios.c`
`apply_dcb_encoder_quirks`): an XFX GTS 250 (10de:0615, 1682:2605), an
EVGA 8500 GT (10de:0421, 3842:c793) and an XFX GT 240 (10de:0ca3,
1682:3003). The core applies the first, the one with a supported ID
([../hw/display.md](../hw/display.md) "Outputs and connectors"). The
other two are for chips it refuses (section 4). Fan chips it only finds
(`therm/ic.c`) and leaves to Linux's hwmon drivers.
nouveau's G92 code is ported already, its context program generator
included, and both run on the live 0x1540. So nouveau has nothing more
to give for the G92 boards, and what it does not know (what NVIDIA's
driver writes, such as the 8800 GT's PTHERM polarity) it cannot give.
The board's facts need the board: the package of section 3.

### 1.5 What stays unknown without the card

- **The unit mask.** Init script 0 writes 0x1540: card A's and card B's
  images `ff0f00ff` and an INIT_XLAT on bits 19:16, and the cards read
  `f30f00ff`. The 8800 GT's image writes `f30f00ff` under a condition on
  0xc040, and the card reads `f30f007f` (nvbios listings of the three
  images, 2026-12-14). The hardware keeps off what it lacks, so only
  the card gives the mask. The core generates the program for the mask
  it reads, so a new mask needs no release, and its first run on a card
  confirms it.
- **The state after the POST** (PTHERM, the sensor, the fan's duty, the
  ROM shadow bit), VRAM size and type (straps in the scripts), the VBE
  framebuffer's address, the BAR sizes, what is connected, and whether
  the DCB tells the truth.

### 1.6 Offering an untested ID: risks and guards

| Guard | Where | On an unknown board |
| --- | --- | --- |
| The INFs | `drv16/nv50.inf`, the kit's `TRY\NV50TRY.INF` (`tools/gen/tryinf.py`) | Windows binds the driver only to listed IDs. The main INF lists the confirmed cards. The second one lists the other IDs of section 1.2 in scope, sits in its own folder and is chosen by hand ([../../INSTALL.md](../../INSTALL.md) section 10) |
| Names | `core/board.c` | each ID of section 1.2 in scope has its name, marked confirmed or not, and an ID without one is named by its chip. On a card not confirmed the open logs a `[W]` line with the issue tracker's address |
| Chipset gate | `core/bar.c` `nv50_core_open`, `core/gr.c` `card_check` | the open refuses any chipset but 0x92 after reading BOOT0 and before its first write: nothing is written, GET_INFO answers "no device", nv50.drv's DriverInit fails and Windows runs its VGA driver. `nv50_core_open_any` (`nv50tool --force`, the card-information tools) opens any chip, and the card check refuses it before the engines are touched |
| Unit mask, context program | `core/gr.c` `card_check` | the program generated for the live mask. A mask without a TPC or a partition, a program over 512 words and a context size out of bounds are refused with nothing written: the engines' first init fails and nv50.drv runs on the VBIOS's VBE modes. A mask not confirmed on a card runs, with a warning in the log |
| Opcodes, budget | `core/bios/init.c` | an unported opcode stops its script loudly, a run stops at 840 opcodes |
| PTHERM | `core/therm.c` | writes only in the 8800 GT's exact state, logs any other |
| Fan | `core/therm.c` | drives a PWM fan with a linear curve or trip points from the VBIOS (trip mode runs on the 9800 GT), leaves any other alone, and one whose trip points would stop it |
| Loud waits, VBIOS-owned VRAM | rules 7 and 6 | a hang logs PGRAPH and PFIFO first |

What Windows shows on a refused card is in
[../../TROUBLESHOOTING.md](../../TROUBLESHOOTING.md) "A card that is
not confirmed", seen in the reference VM with the test switch
`RefuseCardTest` (section 5, G1).

The fan starts at the open, before the card check, so a G92 board the
check refuses still has a PWM fan from its VBIOS driven. The
gaps: not ported: DisplayPort, HDMI infoframes. nouveau's DCB fixup
for the XFX GTS 250 1682:2605 is ported and has run on no card. VRAM
above 1 GiB never ran. A fan the VBIOS runs in a mode the driver does
not drive stays at its POST duty, at boot clocks. The eleven public
images of G92 boards (section 2) show no other gap: their scripts use
ported opcodes only, their fans are of the kinds the driver handles,
and the one DCB that needs nouveau's fixup gets it. So an untested G92
ID risks a start that fails more than a harmful write. An ID enters the
main INF when a run confirms it (CONTRIBUTING.md "Add a graphics
card").

## 2. Evidence without the card

**Public images.** The one public VBIOS collection found, TechPowerUp's,
lists images of many makers for every G8x and G9x model. Its
robots.txt disallows `/vgabios/*/*.rom` and its terms forbid automated
collection, so a person downloads images by hand into `tmp/dl/<name>/`
for the host check (section 3.5). Eighteen of them were read on
2026-12-14 with `nv50tool bios-info --rom` (BIOS.TXT) in the sanitizer
build (`build/cardinfo/asan`), `--chipset` naming the chip of the
non-G92 ones. No sanitizer reported an error. The images stay out of
the repository.

| Board, VBIOS | PCI ID | Chip | Connectors (table) | Fan | External devices | Unported | 0x1540 the scripts write |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Asus 8600 GT 512 MiB, 60.84.54.00.15 | 0402 | G84 | DVI-I, HDMI, TV, 62 | trip PWM, GPIO 9, THERM_EVENT on GPIO 8 | | 0 | `f3030003`, then bits 23:16 `03` or `01` |
| Asus 8600 GT 512 MiB, 60.84.41.00.00 | 0402 | G84 | 2 DVI-I, TV | trip PWM, GPIO 9 | | 0 | `f3030003`, then bits 23:16 `03` |
| Leadtek 8600 GTS 256 MiB, 60.84.41.00.68 | 0400 | G84 | 2 DVI-I, TV | trip PWM, GPIO 9 | | 0 | `f3030003`, then bits 23:16 `03` or `01` |
| Gigabyte 8500 GT 512 MiB, 60.86.34.00.13 | 0421 | G86 | DVI-I, VGA, TV | PWM on GPIO 9, one trip point (125 C) and no duty range: none the driver runs | LM89 at 0x4c | 0 | `f3030001` or `f3010001` |
| MSI 8800 GTS 640 MiB, 60.80.0a.00.02 | 0193 | G80 | 2 DVI-I, TV | ADT7473 at 0x2e, THERM_EVENT on GPIO 8 | LM89 at 0x4c, PX3540 at 0x70 | 0 | `f33f00ff` |
| MSI 9600 GT 1 GiB, 62.94.0d.00.02 | 0622 | G94 | 2 DVI-I, TV | linear PWM, GPIO 9, and an ADT7473 at 0x2e with an 8-register script | | 0 (1 before ZM_MASK_ADD) | `f303000f` or `f30f000f` |
| MSI 8400 GS 512 MiB, 62.98.12.00.40 | 06e4 | G98 | DVI-I, VGA, TV | none | | 0 | `f1010001` |
| Elsa 8800 GTS 512 MiB, 62.92.25.00.05 | 0600 | G92 | 2 DVI-I, TV | ADT7473 at 0x2e, THERM_EVENT on GPIO 9 | PX3540 at 0x70 | 0 | `f30f00ff` |
| MSI 8800 GTS 512 MiB, 62.92.16.00.00 | 0600 | G92 | 2 DVI-I, TV | ADT7473 at 0x2e, THERM_EVENT on GPIO 9 | PX3540 at 0x70 | 0 | `f30f00ff` |
| Asus 9600 GSO 384 MiB, 62.92.3b.00.00 | 0610 | G92 | 2 DVI-I, TV | none, THERM_EVENT on GPIO 9 | | 0 | `f30f00ff` |
| Gigabyte 8800 GT 512 MiB, 62.92.16.00.04 | 0611 | G92 | 2 DVI-I, TV | ADT7473 at 0x2e, THERM_EVENT on GPIO 9 | PX3540 at 0x70 | 0 | `f30f00ff` |
| MSI 9800 GTX 512 MiB, 62.92.3b.00.06 | 0612 | G92 | 2 DVI-I, TV | linear PWM, GPIO 4 | PX3540 at 0x70 | 0 | `f30f00ff` |
| Zotac 9800 GTX+ 512 MiB, 62.92.56.00.05 | 0612 | G92 | 2 DVI-I, TV | linear PWM, GPIO 4 | PX3540 at 0x70 | 0 | `ff0f00ff` |
| NVIDIA 9800 GT 512 MiB, 62.92.52.00.09 | 0605 | G92 | 2 DVI-I, TV | ADT7473 at 0x2e, THERM_EVENT on GPIO 9 | PX3540 at 0x70 | 0 | `ff0f00ff` |
| NVIDIA 9800 GT 1 GiB, 62.92.62.00.07 | 0614 | G92 | DVI-I, HDMI, TV | linear PWM, GPIO 4 | PX3540 at 0x70 | 0 | `ff0f00ff` |
| Club3D 9800 GT 1 GiB, 62.92.84.00.06 | 0614 | G92 | 2 DVI-I | trip PWM, GPIO 4 | PX3540 at 0x70 | 0 | `ff0f00ff`, XLAT on bits 19:16 |
| Palit 9800 GT 1 GiB, 62.92.52.00.07 | 0614 | G92 | 2 DVI-I, TV, 62 | trip PWM, GPIO 4, THERM_EVENT on GPIO 9 | PX3540 at 0x70 | 0 | `ff0f00ff` |
| XFX GTS 250 1 GiB, 62.92.79.00.06 | 0615 (subsystem 1682:2605) | G92 | 2 DVI-I (the board: VGA, DVI-I, HDMI) | linear PWM, GPIO 4 | | 0 | `ff0f00ff`, XLAT on bits 19:16 |

All PCI IDs are NVIDIA's (10de). "Connectors" is the VBIOS's connector
table, TV counting once, and 62 is a type nouveau does not name. A
write that depends on a condition or a strap shows as "or". THERM_EVENT
is the GPIO table's THERM_EVENT_DETECT, the input the 8800 GT's
scripts arm ([../hw/8800gt.md](../hw/8800gt.md) "The halved core
clock"). PX3540 (external device type 0x41) and LM89 (type 0x02) are
nouveau's names. The driver touches neither.

What they show:

- **The fan comes in four kinds**, about evenly: a linear PWM curve (5
  images, the G94's beside an ADT7473), trip points (5: the three G84
  boards, the Club3D and the Palit 9800 GT), an ADT7473 that runs the
  fan by itself, with a THERM_EVENT input (5, as on the 8800 GT), and
  none the driver runs (3). Trip mode is ported for them
  ([../hw/basics.md](../hw/basics.md) "Thermal and fan") and has run
  on no card. The 8500 GT's single trip point would stop its fan below
  125 C in nouveau. The driver leaves that fan alone.
- **The scripts need no more opcodes**: every image's walk meets only
  ported ones. The G94 image used ZM_MASK_ADD (0x97), now ported.
- **0x1540 is never the card's answer.** The G92 images write
  `ff0f00ff` or `f30f00ff`, the other chips their own value, and the
  hardware keeps off what the chip lacks (section 1.5).
- **The connectors** are two DVI-I and TV on most boards, HDMI on two
  (and on the XFX GTS 250), VGA on the G86 and G98 boards. No image has
  DisplayPort. Only the XFX GTS 250's DCB pairs its encoders wrongly, as
  nouveau knows (section 1.4).
- **The external devices** are a voltage controller (PX3540) on most
  G92 boards and an LM89 sensor on two older ones. Neither changes the
  driver's path.

**The host tools on an image**, shown on the three images we own with
nv50tool and the tests built with `-fsanitize=address,undefined`
(2026-12-14):

| Check | Card A 62.92.89.00.07 | Card B 62.92.af.00.0b | 8800 GT 62.92.12.00.04 |
| --- | --- | --- | --- |
| `bios-trace --rom`: walked, refused | 369, 0 | 381, 0 | 314, 0 |
| `bios-info --rom` (BIOS.TXT): scripts, opcodes, distinct, unported | 70, 592, 29, 0 | 70, 598, 29, 0 | 80, 557, 29, 0 |
| `test_bios` with `NV50_TEST_ROM`: the largest script run on the fake card | 210 | 209 | 153 |
| Opcodes in all scripts (nvbios listing) against the 32 ported | all ported | all ported | all ported |
| `fanctl --rom`: fan, external devices | PWM on GPIO 4, linear 60-90 C | PWM on GPIO 4, linear 60-80 C | no PWM fan, ADT7473 at 0x2e |
| `test_therm`: PTHERM's THERM_EVENT_DETECT | none | none | GPIO 9, NEG_1 set |
| Writes to 0x1540 in init script 0 | `ff0f00ff` | `ff0f00ff` | `f30f00ff`, conditional |

Gaps, closed on 2026-12-14: `clocks --rom` now reads the table without
the card, `bios_load` (`tools/linux/nv50tool.c`) takes a file of up to
128 KiB and parses it for `--chipset N`, `nv50tool dcb --rom` lists the
DCB outputs and the other tables without a card, and `bios-trace` walks
every display script and the SUB_DIRECT and SUB targets for its opcode
census, so the census needs no nvbios listing. A sanitizer build goes to its own folder: `make
BUILD=tmp/... CC="gcc -fsanitize=address,undefined"` (CFLAGS on the
command line would replace the Makefile's flags). `tools/cardinfo/check`
builds its own in `build/cardinfo/asan`.

## 3. The card-information package

### 3.1 What it holds

All registers are BAR0 offsets. The tool reads PMC_BOOT_0 first and
stops on 0, `ffffffff` or a chipset outside the NV50 family, then reads
a unit with a PMC_ENABLE bit (0x200) only while the bit is set.

| Fact | How it is read | Access |
| --- | --- | --- |
| PCI config space, 256 bytes: IDs, revision, class, subsystem, BARs, ROM BAR, IRQ, the PCIe link, 0x50 ROM_SHADOW_ENABLE | PCI BIOS INT 1Ah B10Ah or ports CF8h/CFCh, sysfs `config` | read |
| The upstream bridge's first 64 bytes: is this card the primary VGA? | the same | read |
| BAR sizes | all ones into each BAR with memory decode off, restored | writing, behind a switch. sysfs `resource` gives them by reading |
| PMC: BOOT0 0x0, INTR 0x100, INTR_EN 0x140, ENABLE 0x200 | | read |
| HWUNITS 0x1540-0x154c (0x154c: display, video and copy engine present) | | read |
| Strap 0x101000 | | read |
| PFB: 0x10020c size, 0x100200, 0x100204, 0x100250 configuration, 0x100714 type, 0x100320 tag RAM, 0x100e10 and 0x100e14 (MCPs only) | these registers only | read |
| PBUS: 0x1700-0x170c (PRAMIN window, BAR1 and BAR3 modes: has a driver run?), 0x1100 and 0x1140 | | read |
| PTIMER 0x9000-0x9fff (running means POSTed) | | read |
| Clocks: 0x4000-0x40fc, 0x410c, 0x4120-0x423c (GT21x), 0x4600, 0x4700, 0x471c, 0x4800, 0xc040-0xc05c, 0xe18c, 0xe810-0xe8ac | these registers | read |
| PTHERM 0x20000-0x20fff: the sensor (0x20400, 0x20014 on G80), FSRM, inputs, alarms | | read |
| PNVIO 0xe000-0xefff: GPIO 0xe100-0xe10c and 0xe280-0xe28c, their interrupts 0xe050-0xe074, PWM 0xe114-0xe120, PTHERM_INPUT 0xe1f4, the I2C ports' lines, the fan tachometer 0xe720-0xe728 (GT21x) | a sweep on G84-G92, the named registers elsewhere | read |
| Fuses 0x21000-0x21fff (0x1a8: the sensor) | 0x1084 bit 11 set around the read, as nouveau's `nv50_fuse_read` | writing, restored, behind a switch |
| PDISPLAY 0x610000-0x61ffff: 0x610010, 0x610184, 0x610200, DAC, SOR and PIOR state, the VPLLs, ROM_WINDOW 0x619f04 | only with PMC_ENABLE bit 30 and 0x154c bit 2 | read |
| The VBIOS images, analysed on the PC into BIOS.TXT | section 3.2 | |
| VBE (DOS): 4F00h, 4F01h for each mode (PhysBasePtr), the mode in use | BIOS calls | read |
| What is connected: each connector's hotplug line through the GPIO table | | read |
| DAC load detection | writes 0x61a00c, as nouveau's `nv50_dac_sense` | writing, behind a switch |
| EDID | DOS: VBE 4F15h, the VBIOS drives DDC. Linux: the connector's sysfs `edid` | I2C traffic, behind a switch |
| I2C scan, a fan chip's ID registers | the addresses of `therm/ic.c`, one-byte reads | I2C traffic, behind a switch |
| The tool's version, the date, the environment, SHA-256 of each file | | |

The report holds no user or machine name. Its text carries every
decoded table, so a person can read it without our tools. The VBIOS
image is not in the package: it is the card maker's firmware
([../history.md](../history.md) "Decision log" 2026-12-14 "The VBIOS
image stays on the card owner's PC"). The report analyses it on the PC
into BIOS.TXT, and the image stays in `NV50INFO\FIRMWARE\` on the
owner's disk. When BIOS.TXT shows something unexpected, `check` says
so and we ask that owner for the image in the issue
([../../tools/cardinfo/README.md](../../tools/cardinfo/README.md)
"BIOS.TXT").

### 3.2 The VBIOS image: four sources

| Source | Access | Plain DOS, no driver | A vendor driver running | Linux |
| --- | --- | --- | --- | --- |
| PROM, BAR0 0x300000 | read while config 0x50 bit 0 is clear. With it set PROM reads garbage (envytools `docs/hw/bus/bars.rst` "BAR6: PCI ROM aperture") and nouveau clears it, a config write it restores | yes: the POST sets the bit ([../hw/basics.md](../hw/basics.md) "Image"), the report clears it for the read and puts it back | no | `resource0` with no driver bound |
| PRAMIN copy, ROM_WINDOW 0x619f04 then 0x1700 moved there (`bios/shadowramin.c`) | one write to 0x1700, restored | behind a switch | never: 0x1700 is the driver's | no |
| PCI ROM BAR, config 0x30 | a config write and a free address | no | no | sysfs `rom`, the kernel does it |
| The copy at C0000h | system memory, no card access | when the card is the primary VGA | yes | sysfs `rom` returns it for the boot VGA device |

The DOS tool reads PROM and, on the primary VGA card, the C0000h copy,
each with its size from the image chain (at most 128 KiB). BIOS.TXT
compares them and analyses PROM's: the tables, decoded and as bytes,
and the init scripts walked with the core's interpreter in a dry run.
Both images go to `NV50INFO\FIRMWARE\`, outside the ZIP. The C0000h
copy is the runtime image: its tables serve, its init scripts do not,
so with it alone BIOS.TXT decodes the tables and leaves the scripts
out. nouveau's debugfs `vbios.rom` is a fifth source when
nouveau is bound.

### 3.3 Never read

- **The VGA port mirrors** 0x0c0000-0x0c0fff and 0x601000-0x601fff, and
  the legacy ports: 3DAh resets the attribute flip-flop, 3C9h advances
  the palette index, the indexed ports need a write.
- **PFB beyond section 3.1's registers**: PBUS MMIO faults, the set
  unknown ([../hw/basics.md](../hw/basics.md) "MMIO quirks"). **A unit
  off** in PMC_ENABLE, or a display 0x154c calls absent.
- **PROM with the shadow bit set**, and under a vendor driver PROM,
  PRAMIN, BAR1 and BAR3: its BARs may be in VM mode.
- **PFIFO, PGRAPH, PCOUNTER, GT21x's PDAEMON**: nothing about the board.
  No read-to-clear register is known: interrupt status clears by writes.

### 3.4 How it is produced

A 32-bit DOS program, `NV50INFO.EXE` (Open Watcom and DOS/32A, as
`tools/dos/lfbtest`), makes the package. It runs from Windows 98's
"Command prompt only", a boot disk or a FreeDOS stick, which also
serves a PC with Windows XP or any other system: the G92 images seen
are legacy x86 only, so a PC that POSTs the card has the CSM that boots
DOS. After "Restart in MS-DOS mode" it hangs before its first line
([../ddi/runtime.md](../ddi/runtime.md) section 13).

- It reads the state our driver meets, as the PC's BIOS left it after
  the POST, with no other driver on the card. Under a vendor driver the
  clocks, PTHERM, the fan and the display are that driver's, and its
  accesses race the tool's. So the program refuses a Windows DOS box
  (INT 2Fh 1600h) and flags a state after Windows (PMC_ENABLE, 0x1708,
  0x170c, 0x610200).
- It reads config space through the PCI BIOS, BAR0 through DPMI 0800h,
  C0000h and VBE. It reads a whitelist, and clears the ROM shadow for
  the PROM read and puts it back.
- It writes `NV50INFO\` beside itself and a stored ZIP of it.
- The report code is shared with `nv50tool report` over VFIO, which
  gives a reference report of each of our cards. It does not call
  `nv50_core_open`, `nv50_bios_load_prom` or therm's ROM reader (they
  write), but a read-only attach that maps BAR0.

A Windows XP program and a Linux binary are not planned.

### 3.5 The host side

`tools/cardinfo/check` treats a package as untrusted: it unpacks into a
new folder under `tmp/cardinfo/` with Python's `zipfile` (`-I`),
refuses absolute paths, `..` and entries above 1 MiB, executes nothing
from it, reads BIOS.TXT line by line against fixed patterns and parses
image bytes only with the sanitizer build. Then, one line each:

1. Checksums, tool version, the state flags of section 3.4, the chip
   from BOOT0 (section 4), the PCI ID against the INF and pci.ids.
2. The unit mask: the context program the core generates for it on the
   fake card, its words and context size, and whether the mask is
   confirmed on a card, or why the core refuses it.
3. The VBIOS from BIOS.TXT: PROM against C0000h, version, PCIR ID,
   checksum, the tables' versions against what the core parses, the
   DCB outputs and I2C port types against what `core/disp` drives, the
   init scripts' opcode census and unported opcodes, the writes to
   0x1540 and PTHERM, the thermal input, nouveau's DCB fixups by
   subsystem ID. BIOS.TXT's table bytes decoded again by the host's
   `dcb`, `fanctl`, `hpd-state` and `clocks`. With the image sent on
   request (`--rom`), its SHA-256 against the report's, BIOS.TXT
   against the host's own analysis, `bios-trace`, `test_bios`,
   `test_clk` and `test_therm` on it.
4. The registers decoded by the core on the fake card
   (`core/tests/fake_os.c` loaded with the report): VRAM, RAM type,
   partitions against the mask, crystal, boot clocks, PTHERM's divider,
   the sensor, the BAR modes, the VBE address against BAR3 + 16 MiB,
   and a diff against the reference report of our nearest card.
5. A verdict: supported as is, needs its PCI ID, needs porting (a
   list), or out of scope. Then "ask for the firmware" with its reasons
   when BIOS.TXT shows something unexpected.

## 4. The other Tesla chips

What nouveau's chipset table (`nvkm/engine/device/base.c` lines 777 to
1287) uses differently from `nv92_chipset`, 3D classes from
`nvkm/engine/gr/`, display core classes from `nvkm/engine/disp/`. There
is no 0x897d in nouveau. Effort: **S** IDs, context programs and
verification, **M** plus a subsystem variant, **L** a new display,
memory or engine path.

| Chipset | Typical cards | What differs from the G92 path | Effort |
| --- | --- | --- | --- |
| 0x50 G80 | 8800 GTX, Ultra, GTS 320/640 | nearly every part: nv50 BAR, FB, MMU, MC and FIFO (no G84 RAMFC or engine binding), 3D class 0x5097 without the G84 TLB flush, display 0x507d without HDMI, the sensor at 0x20014, its own clock paths, 6 partitions. Its image (section 2): an ADT7473 with THERM_EVENT on GPIO 8, an LM89 | L |
| 0x84 G84 | 8600 GTS, 8600 GT, Quadro FX 370-1700 | only PCI (`g84_pci`). The clock divider register is 0x4700, not 0x4800. 2 TPCs, 128-bit. Its three images (section 2): every opcode ported, a PWM fan on GPIO 9 with trip points (trip mode, PWM 1) | S |
| 0x86 G86 | 8400 GS, 8500 GT, 8300 GS | as G84. 1 TPC. nouveau swaps the VGA and DVI-I connector indices of an EVGA 8500 GT's DCB (10de:0421, 3842:c793, `apply_dcb_encoder_quirks`), not ported. A Gigabyte 8500 GT's image (section 2): every opcode ported, a fan with one trip point and no duty range that the driver leaves alone | S |
| 0x92 G92 | section 1 | | S per ID |
| 0x94 G94 | 9600 GT, 9600 GSO 512, 9800 GT (0620) | g94 bus, GPIO (32 lines), I2C (pads shared with DisplayPort AUX), PCI. Display core 0x887d with 4 SORs and DisplayPort. Clock references by 0xc050 and 0xe81c + 0x28. 4 TPCs. Its image (section 2): ZM_MASK_ADD (now ported), a linear PWM fan on GPIO 9 beside an ADT7473 its scripts program (which of them runs the fan is open), no DisplayPort connector | M, L with DisplayPort |
| 0x96 G96 | 9500 GT, 9400 GT, GT 120 | as G94. 2 TPCs | M |
| 0x98 G98 | 8400 GS (later), 9300 GS, G 100 | as G94, and G98's DEVINIT, MC and FIFO (video engines renamed, PGRAPH unchanged). Divider 0x4700. 1 TPC. An MSI 8400 GS's image (section 2): every opcode ported, no fan in its tables | M |
| 0xa0 GT200 | GTX 260, 275, 280, 285, 295 | 3D class 0x8397, a context program that depends on the RAM type, 10 TPCs of 3 MPs (trap registers and zcull setup differ), display 0x837d, G94 GPIO, its own clock paths, 512-bit, up to 2 GiB, an ISA where saturate flushes NaN to 0 | M-L |
| 0xa3 GT215, 0xa5 GT216, 0xa8 GT218 | GT 240, GT 220, GT 210 | new clocks (0x4120 on, fractional VPLLs), DEVINIT, FB (DDR3, GDDR5), MC, THERM, PMU, a copy engine, display 0x857d with HDA audio and DisplayPort, 3D class 0x8597, VBIOS 70.xx. nouveau replaces the whole DCB of an XFX GT 240 (10de:0ca3, 1682:3003), not ported | L |
| 0xaa MCP77/78, 0xac MCP79/7A | GeForce 8200, 9300, 9400 IGPs, ION | integrated: VRAM is stolen system memory, no PROM (the VBIOS sits in the board's BIOS), mcp77 clocks and MMU, display 0x887d | out of scope |
| 0xaf MCP89 | GeForce 320M (Apple) | integrated, 3D 0x8697, display 0x857d | out of scope |

**What in our code assumes the G92**: `core/bar.c` and `core/gr.c`
(the chipset gate, one mask column, trap registers below 0xa0, zcull
`0x800`),
`core/clk.c` (0x92 only), `core/therm.c` (PWM clock below 0x94, the
PTHERM guard 0x84-0x93), `core/disp/` (2 SORs, the G84 class methods,
bit-banged I2C only), `core/bios/tables.c` (PLL map below 0xa3),
`core/intr.c` (PFIFO decoding below 0xa3), `pushbuf/nv50_classes.h`
(3D class 0x8297), `pushbuf/g3d.h` (TLS and stack for 8 TPCs of 2
MPs), `shader/backend/nv50/sim/sim.c` (the G80 saturate rule), the
G92 boards in `core/board.c` and the INFs, `nv50tool info` and
`bios_load`.

**Order.** The G92 IDs, then G84 and G86: nouveau's `nv84_chipset` and
`nv86_chipset` (base.c 880-941) use the G92's implementations in every
part but PCI, and their boards are cheap and plentiful. Then G94, G96
and G98 together (one display and I2C variant, DisplayPort last), then
GT200 for the GTX 260 and 280 owners, GT21x and G80 on demand. Out of
scope: mobile chips (LVDS is not ported, the VBIOS lives in the
laptop's BIOS), the MCPs (integrated, system memory as VRAM, chipsets
without Windows 98 support), two-GPU boards until one GPU works.

## 5. Steps

| Step | What | Exit criterion |
| --- | --- | --- |
| T1 | The report code (portable, read-only) and `nv50tool report` | the 8800 GT's report over VFIO has every fact of section 3.1. A host test on the fake card counts zero writes without the switches. `make test` and `make watcom-check` pass |
| T2 | `NV50INFO.EXE`: a DOS backend (PCI BIOS, DPMI 0800h, C0000h, VBE, a file and a stored ZIP) | a FreeDOS self-test in QEMU as `tools/dos/lfbtest`'s. The VM booted into DOS with the 8800 GT: the report equals `nv50tool report` after the same POST but in the moving values (PTIMER, temperatures, tachometer). The test PC in "Command prompt only" (the owner's hands, 10 minutes): the same against card A |
| T3 | `tools/cardinfo/check` (section 3.5) | the three cards' reports read "supported as is", one with mask `030f00bf` "needs a context program", one with chipset 0x94 "needs porting". The image checks run in the sanitizer build |
| T5 | The documents: CONTRIBUTING.md "Add a graphics card" says how to make the package, the tool's README, `docs/tools.md` | `make doc-check` passes |
| C1 | The context-program generator in the core: nouveau's `ctxnv50.c` ported whole (every chipset branch, nouveau's function names and order), portable and free of hardware access. `nv50_gr_init` generates the program and the default context for the live chipset and 0x1540 and uploads them as today. A table of the masks confirmed on a card replaces `ctxprogs[]`, the gate refuses a generator failure, a program over 512 words, an implausible context size and a mask without a TPC or a partition. The committed programs become the tests' reference, the VxD carries the generator only. `tools/cardinfo/check` takes the program's size from the core | `make test`: the generator's program, context size and default image equal the committed programs for `030f00ff` and `030f007f` byte for byte, and golden digests of nouveau's generator for every chipset `ctxnv50.c` knows. A cross-check against nouveau's source in `ref/` over a sweep of masks finds zero differences. The generator's tests pass under the sanitizers and built with Open Watcom. The golden traces stay byte for byte. On the 8800 GT `make hw-test` and a VM session with the guest tests, the log naming the generated program. A start on the GTS 250 (the owner's hands) |
| G1 | The 9800 GT before a report: board names by ID for every G92 ID, the second INF for the IDs not confirmed, the refusal seen under Windows (a test switch makes `card_check` refuse in the VM), nouveau's DCB fixup for 1682:2605, `clocks --rom` and a DCB listing without a card | each with its host test. What Windows shows on a refused card is in TROUBLESHOOTING.md. The second INF installs from its folder in the VM |
| G2 | The 9800 GT with a report and a try: `NV50INFO.ZIP`, the driver's log from `NV50TRY.INF` and the tester's results in an issue | the check's verdict. A new mask joins the confirmed masks (C1) after the run |
| G3 | The 9800 GT confirmed | a tester's run meets the bar of CONTRIBUTING.md "Add a graphics card", or `make hw-test` and the guest test programs pass on a card of ours. The ID moves to the main INF with its README row and `docs/hw/9800gt.md` |
| R1 | Each other G92 ID | G2 and G3 for it |
| N1 | G84 and G86 without a card | the generator enabled for the chipset (C1), the divider register by chipset, golden traces with a G84 and a G86 BOOT0. `make test` passes, the G92's traces unchanged byte for byte |
| N2 | G84 and G86 on a card | `make hw-test`, the stress test and the conformance suites on it (rule 1), the kit on a PC |

**Done (2026-12-14).**

- T1: `tools/cardinfo/report.c` and `nv50tool report`. The 8800 GT's
  report over VFIO, the card on the host's vfio-pci with the VM off,
  BAR0 mapped for reading only: 52324 reads, 0 refused, 0 writes,
  19554 registers, every fact of section 3.1 but VBE (the DOS
  program's), the image equal to the archived 62.92.12.00.04 byte for
  byte. Its facts agree with `nv50tool info`, `clocks`, `fanctl`,
  `hpd-state` and [../hw/8800gt.md](../hw/8800gt.md): units
  `f30f007f` and nv92_tpc7, 512 MiB GDDR3, crystal 27 MHz, 399.6 /
  810 / 499.5 MHz, the ADT7473 at 0x2e, THERM_EVENT_DETECT on GPIO 9.
  Taken once after a Windows VM session (state "a driver has run:
  PGRAPH is on, a BAR channel") and once after `nv50tool post
  --force`. `test_cardinfo` counts the writes (none with the ROM
  shadow clear or under a driver, the PROM read's two with it set) and
  no read of section 3.3, in `make test` and built with Open Watcom in
  `make watcom-check`.
- T2: `NV50INFO.EXE` (`tools/dos/nv50info/`), the DOS backend. Its
  FreeDOS self-test in QEMU passes (no card: QEMU's VGA with `/ANY`,
  the exit codes, the ZIP read back, `check`'s "out of scope"). In the
  VM booted to "Command prompt only" with the 8800 GT (2026-12-14):
  the POST leaves config 0x50 bit 0 set, and a read-only package has
  the C0000h copy alone, which is the runtime image
  ([../hw/basics.md](../hw/basics.md) "Image"). So the default clears
  the bit for the PROM read and puts it back: `NV50INFO /Q` made 52324
  reads, 0 refused, 2 writes, 0x50 read `00000001` before and after,
  and PROM.ROM is equal to the VFIO package's and the archived image
  byte for byte (SHA-256 `44f123bd...`). A run right after without the
  PROM read (a switch the tool had until 2026-12-15) made 19556 reads
  and 0 writes, found the bit set again and kept the C0000h copy alone.
  REGS.TXT against
  the VFIO reference: the same 19554 registers, the unit mask, VRAM,
  PFB, the strap and PMC_ENABLE equal. 3874 differ: 3865 in PDISPLAY
  (the VBIOS's text mode against the display after `post --force`),
  0x1700, 0x4080, 0xe800, 0xe804, PTHERM 0x20044 and 0x20444 (the x86
  POST against `post --force`), and the latches 0x9088, 0xe104 and
  0x20008. The state reads "after POST, but a driver ran before": no
  POST clears 0x1704. `check` reads "supported as is" on both, on the
  package without PROM with a note that asks for a run with it. In a
  Windows DOS box it
  refuses with exit 3, with `/WIN` it reads the driver's state (PGRAPH
  on, BAR1 and BAR3 in VM mode).
- T5: CONTRIBUTING.md "Add a graphics card" goes through the package
  and the verdicts, the issue template asks for `NV50INFO.ZIP`, and
  `make baremetal` puts NV50INFO into the kit's `CARDINFO\` with a
  `README.TXT` for the card's owner and zips that folder alone as
  `NV50INFO-<version>.zip`, which CI keeps and a release publishes.
- T3, on the 8800 GT: `check` on its package reads "supported as is",
  the image checks in the sanitizer build. The same package with the
  9800 GT's ID 0614 and mask `f30f00bf` reads "needs a context program
  and its PCI ID", the harness's 240 words in `build/`. `make test` runs
  the synthetic verdicts, chipset 0x94 "needs porting" among them, and
  the hostile packages.
- The image out of the package, the owner's decision of 2026-12-14
  ([../history.md](../history.md) "Decision log"): the report analyses
  the image where it was read into BIOS.TXT, the images go to
  `NV50INFO\FIRMWARE\`, the package format is 2 and `check` judges from
  BIOS.TXT. On the 8800 GT `nv50tool report` over VFIO and `NV50INFO
  /Q` in plain DOS in the VM (2026-12-14): neither ZIP holds an image
  (DOS: REPORT, REGS, PCI, BIOS and VBE.TXT, 344 KiB), PROM.ROM is the
  archived 62.92.12.00.04 byte for byte. BIOS.TXT is 24409 bytes in DOS,
  equal to the VFIO one but for the tool line and the C0000h copy that
  only DOS reads: 80 scripts, 557 opcodes, 29 distinct, none unported,
  0x1540 written `f30f00ff` under condition 09, the ADT7473 at 0x2e with
  its 29-register script at 0xd66d, THERM_EVENT_DETECT on GPIO 9 with
  log 3/2, the tables decoding the same from its hex alone. `check`
  reads "supported as is" on both with no request for the firmware, and
  the host decodes the hex to the same 68 lines. `ref/8800gt/` is now
  that DOS package's REGS.TXT and PCI.TXT. `NV50INFO.EXE` grew from
  166014 to 214286 bytes. A thousand mutated images under
  `-fsanitize=address,undefined` find no fault in the report's code,
  only the interpreter's shifts ([../open-points.md](../open-points.md)).
- G1: `clocks --rom` and the DCB listing without a card. nouveau's DCB
  fixup for 1682:2605 in `core/bios/tables.c`: the core reads config
  dwords 0 and 0x2c at the open, and every reader of the DCB gets the
  repaired entries. `test_bios` checks them against nouveau's values on
  the fake card with that board's IDs in configuration space, and the
  ROM's without them. `nv50tool dcb --rom` on that board's public image
  with `--subsys 1682:2605` lists the repaired entries and the ROM's,
  and `check` passes the subsystem on (2026-12-14). `core/board.c` names the 17 G92 IDs of
  section 1.2 in scope, 2 confirmed, and an unknown ID by its chip, for
  the log, the tab, the OpenGL renderer and the card-information tools,
  with no change to the interface (API 9). The open logs a `card:` line,
  a `[W]` one with the issues address on a card not confirmed, and
  refuses a chipset other than 0x92 before its first write (`test_fifo`:
  no write to `PMC_INTR_EN`, BAR1 or `PMC_ENABLE`, the golden traces
  byte for byte). The kit's `TRY\NV50TRY.INF` (`tools/gen/tryinf.py`)
  lists the 15 IDs not confirmed, and `check_version.py` keeps it equal
  to `NV50.INF` but for the models and their names, disjoint from it
  and listed in INSTALL.md section 10. The test switch `RefuseCardTest`
  showed both refusals in the reference VM, the VBE desktop and
  Windows' VGA driver ([../testing.md](../testing.md) 2.3). A kit built
  with the 8800 GT marked not confirmed installed from `TRY\` and ran
  `D3DTEST` with 0 failures. The
  normal build after it: `d3dtest`, `d3d8test` and `gltest` with 0
  failures, the log naming "a confirmed card", `make hw-test` passes
  (2026-12-14).
- The public images of section 2 asked for three changes, all in the
  core. ZM_MASK_ADD (0x97), ported from nouveau's `init_zm_mask_add`:
  the G94 image's walk now meets no unported opcode (95 scripts, 646
  opcodes), and the chipset gate stays at 0x92. Trip mode
  ([../hw/basics.md](../hw/basics.md) "Thermal and fan"), checked by
  `test_therm` against nouveau's code worked by hand. Linear and
  fan-less tables behave as before: the golden traces, and the
  register trace and log of `core/therm.c` before and after over a
  0-130 C sweep in every mode, equal on the owner's four images and on
  the 13 public ones without trip points. With the Club3D 9800 GT's
  table the driver runs 35 % at 40 and 60 C, 85 % at 80 C and 100 % at
  100 C, with the Palit's 55, 55, 100 and 100 %. Trip mode has run on
  no card. The XFX fixup is G1's. REPORT.TXT and BIOS.TXT name trip
  mode and the points. On the 8800 GT (2026-12-15): `make hw-test`
  passes, and a VM session logs the same `therm:` lines as before and
  `d3dtest` 320 lines with 0 failures.
- C1: `core/grctx_nv50.c` and
  `core/grctx_nv40.h` are nouveau's `ctxnv50.c` and `ctxnv40.h`, ported
  mechanically with the chipset, 0x1540 and the RAM type as parameters
  and `BUG_ON` as an error, and `core/grctx.c` has the confirmed masks
  and the refusals ([../hw/ctxprog.md](../hw/ctxprog.md) "The generator
  in the core"). The card check generates for the live mask before the
  first write and outside the core lock, and keeps the program and the
  default context's non-zero words (2 KiB and 17856 bytes on the 8800
  GT). The committed programs are the tests' reference in
  `core/tests/ctxprog/`. `make test`: the program, the size and the
  whole default image equal them for `030f00ff` and `030f007f` byte for
  byte, 71 golden digests over the 14 chipsets match, and both golden
  trace sets stay byte for byte. `make ctxprog-check` against
  `ref/linux`: 4262048 inputs over the 14 chipsets, every value of the
  20 bits that matter on 0x92, 0 differences, 287 s. The tests run clean
  under `-fsanitize=address,undefined`, and `test_ctxprog` built with
  Open Watcom prints GCC's digests. `nv50core.vxd` went from 280828 to
  278420 bytes, `NV50INFO.EXE` from 132774 to 166014. On the 8800 GT
  (2026-12-14): `make hw-test` passes, and a VM session logs the
  generated program, 240 words and context 66600 bytes on a confirmed
  mask, no `[E]` line, `d3dtest` 320 lines, `d3d8test` 356 lines and
  `gltest` 7502 checks with 0 failures. `check` reads "needs its PCI ID"
  for T3's package with ID 0614 and mask `f30f00bf`: 240 words, the
  mask not confirmed. On card A in the test PC (2026-12-15) the driver
  logs the generated program, 259 words and context 66700
  bytes on a confirmed mask, no `[E]` line, and `d3dtest` (320 lines,
  `legacy` 130, `fog` 27), `d3d8test` (356 lines) and `gltest` (7502
  checks) run with 0 failures ([../hw/gts250.md](../hw/gts250.md)).
- T2 on card A in the test PC, a real PC (2026-12-15): in a DOS box
  NV50INFO refuses with exit code 3, and `/WIN` reads on, without PROM.
  `NV50INFO /Q` ran in MS-DOS mode from a PIF
  ([../testing.md](../testing.md) 3.2.18): the restart's POST gives the
  state "after POST only", config 0x50 reads `00000001` before and after
  the PROM read, PROM.ROM is the archived 62.92.89.00.07 byte for byte,
  BIOS.TXT walks 70 scripts and 592 opcodes with none unported, and the
  VBE framebuffer is at BAR3 + 16 MiB. `check` reads "supported as is",
  and its REGS.TXT and PCI.TXT are `tools/cardinfo/ref/gts250/`, which
  `check` now takes for a GTS 250 or a G92 with its unit mask. The two
  images side by side show which tables the copy at C0000h does not keep
  ([../hw/basics.md](../hw/basics.md) "Image"). Now a package without
  PROM has its thermal table, fan, performance table and scripts not
  judged, and its verdict asks for a run in plain DOS: a second `/WIN`
  run on card A reads "supported as is, as far as the runtime copy
  shows: ask for a run in plain DOS". NV50INFO's screen lines wrap at
  79 characters.
- T3 on the 8800 GT and card A: both packages from plain DOS read
  "supported as is" with no request for the firmware. Card B's report
  is not taken yet.
- The shutdown dialog's path on the 8800 GT in the VM (2026-12-15):
  after "Restart in MS-DOS mode" NV50INFO hangs in DOS/32A's FPU probe,
  with W98NV50 and with Windows' VGA driver before it. With the hang
  worked around ([../testing.md](../testing.md) 3.2.18) it runs to its
  end, config 0x50 reads `00000001` before and after, PROM.ROM is the
  archived 62.92.12.00.04 byte for byte, `check` reads "supported as
  is" on both, and `exit` brings Windows back with W98NV50 working (no
  `[E]`, `d3dtest` 0 failures). What the driver's run changes is in
  [../../tools/cardinfo/README.md](../../tools/cardinfo/README.md)
  "What the package holds". The tool loses `/NOPROM` and `/PROM`, and
  `/WIN` leaves its usage text (the owner's decision).

## 6. Open questions for the owner

1. **Buying cards.** A 9800 GT and a G84 or G86 card cost little and
   save remote debugging.
2. **The FreeDOS stick.** An image of our own (with its GPL sources) or
   FreeDOS's own USB image?
3. **G80.** The 8800 GTX and Ultra are wanted by collectors, at effort L.
