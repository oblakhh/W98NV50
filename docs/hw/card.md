# The card: MSI GeForce GTS 250 (G92b, NV92)

What the chip and board are, what the VBIOS leaves behind, how the card
behaves across POST and resets, its clocks and its fan. Every number here
was read on this card; the evidence (tool, file, date) follows each fact.
"(log DATE)" points at the dated entry in `docs/hw/history.md`.
Display, 2D, 3D and the core bring-up have their own documents
(`README.md` in this directory lists them).

## Identity

| Item | Value | Evidence |
| --- | --- | --- |
| PCI ID | `10de:0615` rev a2 | `lspci -nnk`, 2026-11-01 |
| Subsystem | MSI `1462:1543` | `lspci`, VBIOS PCIR, 2026-11-01 |
| Functions | one; no HDMI audio function | `lspci`, 2026-11-01 |
| PMC_ID (BOOT0, 0x0) | `092a80a2`: chipset 0x92. The G92b reports 0x92, so the NV92 context program applies (`docs/hw/ctxprog.md`) | `nvapeek` under nouveau, `nv50tool info` over VFIO, the VxD's GET_INFO, 2026-11-01 |
| HWUNITS (0x1540) | `f30f00ff`: `(live ^ 0x030f00ff) & 0x03ff03ff == 0`, so the committed context program's unit mask matches; bits 28-31 (UNK28, UNK29, VDEC, UNK31) are set and outside the generator's mask | `nvapeek`, 2026-11-01; `nv50_core_check` reads it before any write |
| VRAM | 1 GiB GDDR3, 256-bit bus. PFB_MEM_AMOUNT 0x10020c = `40000000`; `nv50tool info` reports 1024 MB, 1022 MB usable | nouveau boot log, `nvapeek`, `nv50tool info`, 2026-11-01 |
| PFB config after POST | 0x100200 = `01001000`, 0x100204 = `01559000` | `nvapeek`, `nv50tool info`, 2026-11-01 |
| Tag RAM (compression) | NV_PFB_COMP_MAX_TAG 0x100320 = `0xfbf`: 4032 cells, one per 64 KiB page in SINGLE mode, 252 MiB of compressible VRAM. Set by the hardware/VBIOS; nouveau reads it and never writes it, nothing to initialise | ref/dumps after-3d and nouveau-fan dumps; `core/comptag.c` log line, 2026-11-10 |
| Reference clock | crystal 27 MHz (strap 0x101000 = `9f42949a`) | `nv50tool clocks`, 2026-11-09 |

### PCI resources

| BAR | Size | Type | Host address (01:00.0) | Guest-physical in the VM (00:03.0) |
| --- | --- | --- | --- | --- |
| BAR0 (MMIO) | 16 MiB | 32-bit, non-prefetchable | `f6000000` | `fc000000` |
| BAR1 (VRAM aperture) | 256 MiB | 64-bit, prefetchable | `e0000000` | `e0000000` |
| BAR3 (instance memory aperture) | 32 MiB | 64-bit, non-prefetchable | `f4000000` | `fa000000` |
| BAR5 | 128 B | I/O | `e000` | |
| Expansion ROM | 128 KiB | | | |

`lspci -vv`, 2026-11-01; the guest addresses from nv50core.vxd's PCI scan
(command register `0107`, interrupt line 11), 2026-11-01. The VxD maps
BAR0, BAR1 and BAR3 with `_MapPhysToLinear`; three load/unload cycles got
the same linear addresses.

### Host placement

- At 0000:01:00.0 behind root port 00:01.0. IOMMU group 2 = {00:01.0,
  01:00.0}: the card is the only endpoint in its group
  (`/sys/kernel/iommu_groups`, 2026-11-01).
- `reset_method` offers `bus` only: no FLR, as expected for a G92
  (2026-11-01). What a bus reset does: "POST and reset" below.
- The host's boot VGA is the iGPU (`boot_vga` 1 on 00:02.0, 0 on
  01:00.0), 2026-11-01.
- Interrupts are INTx (PCI 0x3C). In the VM VPICD virtualizes IRQ 11 as
  shareable and the VxD's handler claims it only when PMC_INTR shows a
  source (2026-11-02; `docs/hw/bringup.md` "Interrupts").

### PMC_ENABLE (0x200) in the states seen

| State | 0x200 | Evidence |
| --- | --- | --- |
| Never POSTed since power-on (UEFI host, nothing loaded) | `40030000` | `nv50tool info`, 2026-11-01 |
| After the VBIOS's own POST (option ROM in the VM) | `c0110111` | `nv50tool info`, VxD REG_PEEK, 2026-11-01 |
| nouveau running; also ours after `nv50_core_init` | `dff3d113` | `nvapeek`, `nv50tool init`, 2026-11-01 |

## Board variants: the second card (2026-11-14)

Two MSI GTS 250 1 GB boards have run this driver. Card A is the one every
measurement in this document before 2026-11-14 comes from; since then it
sits in the bare-metal PC (install/BAREMETAL.md). Card B replaced it in
the VFIO host on 2026-11-14. Same chip and board ID, a different VBIOS
build and different memory setup:

| Item | Card A | Card B | Evidence (card B) |
| --- | --- | --- | --- |
| PCI ID, subsystem | `10de:0615` rev a2, MSI `1462:1543` | same | `lspci -nn`, sysfs |
| Host placement | 01:00.0, IOMMU group 2 with root port 00:01.0 | same | sysfs |
| BARs, ROM BAR | 16 / 256 / 32 MiB, I/O 128 B, ROM 128 KiB | same | `lspci -vv` |
| BOOT0, HWUNITS 0x1540, VRAM 0x10020c | `092a80a2`, `f30f00ff`, `40000000` | same | `nv50tool info`, `peek` |
| Strap 0x101000 | `9f42949a` (ramcfg group 6 of 8) | same | `nv50tool clocks`, `bios-trace` |
| Boot clocks, PLL registers | core 399.6, shader 810, memory 399.6 MHz; c040 `2c801c33`, mpll `90596400`/`00002505` | same, register for register | `nv50tool clocks` |
| VBIOS | 62.92.89.00.07, MSI part `MSINV154MS.460`, 119 blocks | **62.92.AF.00.0B**, MSI part `MSINV154MS.3B0`, dated 11/13/09, 121 blocks, checksum 0, no UEFI image (PCIR last-image bit) | `nv50tool rom`, nvbios |
| Top performance level | 760 / 1836 / 1150 MHz (core/shader/memory), 1.20 V, timing entry 16: a factory overclock | **675 / 1620 / 1000 MHz, 1.12 V, timing entry 18**: reference clocks | `nv50tool clocks --rom`, nvbios |
| Low level | 300 / 600 / 100 MHz, vdec 300 | 300 / 600 / 100 MHz, vdec 200 | same |
| VBIOS strap override (nvbios "Straps 0") | select `7ffe23ff` value `00009400` | select `7ffe23c3` value `00009418` | nvbios |
| DCB outputs | DVI-I x2: ANALOG OR 1 + TMDS OR 0 on I2C 0, ANALOG OR 2 + TMDS OR 1 on I2C 1 | same | nvbios |
| Connectors | DVI-I x2, plus COMPOSITE / S_VIDEO / RGB entries (no DCB TV output) | DVI-I x2 only | nvbios |
| GPIO | FAN_PWM 4, VID_0 5 (default 1), THERM_SHUTDOWN 8, SLI_SENSE_0 11, ATX_POWER_BAD_ALT 12, SLI_SENSE_1 14 | FAN_PWM 4, **VID_0 5 (default 0) and VID_1 6**, **FAN_TACH 7**, THERM_SHUTDOWN 8, SLI_SENSE_0 11 | nvbios |
| Init script table | 5 main scripts | 6 main scripts; `bios-trace` walks 381 opcodes, none refused | `nv50tool bios-trace` |
| Memory controller after POST (under nouveau) | timing registers 0x100224-0x10023c, 0x1002c0-0x1002ec, refresh 0x100210 = `80003434`; per-lane delays 0x100760-0x1008e0 trained, non-uniform | different timings, 0x100210 = `80004141`; the per-lane delays at uniform defaults (`11111111`, `00000000`, `44444444`, `22222222`): different memory chips or a different training scheme | ref/dumps/2026-11-01-after-modeset.txt vs 2026-11-14-newcard-nouveau-after-modeset.txt |
| PMC, PFIFO after nouveau's modeset | | identical to card A | same dumps |

Consequences:

- The driver runs both unchanged. Nothing here touches memory
  initialisation (the VBIOS owns it), and both boards boot at the same
  clocks, so 2D, 3D and display behave alike. Card B's results:
  `make hw-test` passes (fixtures 271, ff 63834 checks, nv50 3027 runs and
  24 linked draws, MSAA, compression, Z conversion; 1 min 57 s), `nv50tool
  stress 120 1 1` ok (1748 rounds, 1478 verifies, injected faults
  recovered), and in the VM ddtest, d3dtest, d3dtest legacy, d3d8test,
  d3d8test fsaa and gammatest report 0 failures (2026-11-14).
  3DMark2001 SE (default benchmark, vsync off, quiet host): **23323** on
  card B against 22961-22979 on card A (2026-11-10, Profile on; a later
  build since). Per test, card B / card A: Car Chase 322.7/155.4 vs
  317.5/156.1, Dragothic 330.8/188.6 vs 323.9/184.5, Lobby 334.9/189.8
  vs 333.6/185.8, Nature 138.2 vs 135.0 fps, fill rate 3040/13628 vs
  2993/13507 MTexels/s, high polygon 146.0/81.5 vs 143.1/80.6 MTriangles/s,
  vertex shader 301.3 vs 295.9, pixel shader 670.5 vs 653.0, advanced pixel
  shader 280.8 vs 273.9 fps, point sprites 36.5 vs 37.0 MSprites/s: within
  1-3 %, as two boards at the same clocks should be.
- **The VM's option ROM file must be the installed card's.** run-win98.sh
  hands `$ROM` to QEMU, and SeaBIOS runs it: card A's image on card B would
  run card A's init scripts and memory setup. `$ROM` holds card B's dump
  since 2026-11-14 (sha256 `8ed1c39e...6db2`); card A's is kept beside it as `vbios-62.92.89.00.07.rom`, which `test_bios` reads.
- Fan control (`core/therm.c`) works on card B (auto mode, 41 C, 35 %,
  2026-11-14). Card B has a tachometer GPIO the code does not read yet.
- After the host boot of 2026-11-14 card B was already POSTed
  (PMC_ENABLE `c0110111`, VRAM and PTIMER live): the host BIOS was set to
  "Init Display First: PEG" (since 2026-11-06), which makes the CSM run
  the legacy ROM at host boot. Card A was last measured cold on
  2026-11-01, before that setting. Back on IGP first, card B is cold after
  a host reboot (`40030000`) and the VM POSTs it as it did card A
  (docs/environment.md section 2).

## The VBIOS

The tables below describe card A's image; card B's differences are in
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
0x50 bit-0 step), 2026-11-01. The image is kept outside the repository
(docs/history/handover.md §9.3); tests that need it take `NV50_TEST_ROM` and skip
without it. No listing of it is committed: `test_bios` makes the nvbios
listing of the init scripts from the ROM at test time
(`tools/gen/nvbios_fixture.py`, 2026-11-18; until then the listing was
committed as `core/tests/bios/gts250-scripts.txt`), and the always-on
listing comparison runs on the synthetic ROM
(`core/tests/bios/synthetic-scripts.txt`). The image is not in the
repository: `ref/dumps/2026-11-01-nouveau-bind-warm.trace.xz` recorded
nouveau's 15232 dword reads of PROM (0x300000-0x30edff), the whole
60928-byte image; those reads are stripped from the trace in the whole
history (a comment line marks where, 2026-11-18; docs/public-release.md
item 2). `nv50tool bios-trace` on the card's PROM walks the same
instructions as on the ROM file (2026-11-08).

### Tables (DCB, I2C, display scripts, PLL limits)

| Table | Content | Evidence |
| --- | --- | --- |
| DCB 4.0 | entry 0 ANALOG, DAC1 (`or` mask 2), I2C 0, connector 0; entry 1 TMDS, SOR0 (`or` 1), I2C 0, connector 0 (HDMI-capable); entry 2 ANALOG, DAC2 (`or` 4), I2C 1, connector 1; entry 3 TMDS, SOR1 (`or` 2), I2C 1, connector 1. Every entry offers both heads. `or` is a bitmask; nvbios prints the index | nvbios, `nv50tool disp-probe`, 2026-11-01 and 2026-11-08 |
| Connectors | two DVI-I connectors. Connector 0 = "port 1" of the display policy = DVI-I-1 under nouveau; connector 1 = "port 2" | `disp-probe`, 2026-11-08; `docs/display-policy.md` |
| I2C | port 0 = PNVIO location 0 (bit-bang at 0xe138), port 1 = location 1 (0xe150); the table's default port 2 = location 3 (0xe180) | `disp-probe`, `core/bios`, 2026-11-08 |
| Display script table | version 0x21; TMDS subtables 6/7 with scripts 0xb822/26/27 and clock-compare scripts of 3-6 ZM_REG each; DAC subtable 0 with empty scripts. The TMDS output's clock-compare entry clkcmp[1] is 0 (stage 3.0 has no script, "missing IEDT RSS 1") | nvbios; `disp-set`, 2026-11-08 |
| OnInt2 scripts | SOR0/TMDS (dcb 1) 0xb661: 31 opcodes, 19 register writes, among them 0x61c00c/10/14/18 and the 0x61c0e8/ec INIT_XLAT pairs from 0x21048; DAC2 (dcb 2) 0x11bb: 1 opcode, 0 writes | `disp-set`, 2026-11-08 |
| BIT A DAC test value | 497 (nouveau's default is 340); `nv50_bios_dactestval` | `disp-probe`, 2026-11-08 |
| Strap / ramcfg | strap 0x101000 = `9f42949a` selects ramcfg group 6 of 8 | `nv50tool bios-trace`, 2026-11-08 |
| PLL limits, VPLL | VCO1 250-500 MHz, input 4-14 MHz, N 20-255, M 1-2; VCO2 500-1000 MHz, input 27-75 MHz; P <= 6; reference 27 MHz | nvbios `-p pll`, `core/bios`, 2026-11-08 |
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
  offsets, same opcodes; the POST dry run (scripts 0-4, then the script at
  init table + 14, 0xddb2) walks 365 opcodes in nvbios's order; the whole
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
  through the 0x601000 port mirror means "adaptor not initialised";
  otherwise the scripts are only walked. `nv50tool post` honours it,
  `--force` overrides it.

### VRAM the VBIOS owns (CLAUDE.md rule 6)

- The first 256 KiB: the VGA planes, the font and the VBIOS's own EVO
  instance block (0x610010 = 1 at boot points at VRAM 0). A native
  desktop placed at VRAM 0 overwrote them; the framebuffer moved to VRAM
  1 MiB for that reason (2026-11-08, `docs/hw/display.md`).
- The last 1 MiB.
- nouveau does not read these from the card: `ram/ramnv50.c:546-547`
  hardcodes `rsvd_head` 256 KiB and `rsvd_tail` 1 MiB; ours are the same
  (2026-11-01).
- Our instance-memory carve-out sits right below the tail: 32 MiB at
  VRAM 0x3df00000 on this card (`nv50tool init`, 2026-11-01); 16 MiB at
  0x3ef00000 since 2026-11-15, BAR3's upper 16 MiB being the VBE alias
  of VRAM 0 (`docs/hw/bringup.md`; written, not yet run on the card).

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
| With "Init Display First: PEG" the host's CSM runs the legacy ROM at boot, a full POST: PMC_ENABLE `c0110111`, VRAM and PTIMER live before anything bound the card | `nv50tool info` after a host boot, card B, 2026-11-14 |
| The option ROM run by SeaBIOS in the VM (x-vga) POSTs it: afterwards PFB is exactly as nouveau sets it (`01001000`, `01559000`, `40000000`), PTIMER runs, PMC_ENABLE `c0110111` | `nv50tool info` after a VM run, 2026-11-01 |
| vfio-pci's secondary-bus reset (on every open and release of the device, and at every QEMU start and `system_reset`; 1.1 s each) **does not reset the GPU core**: PTIMER kept counting across resets (0x33356c29fa0 -> 0x33854ae0f80 = 21.4 s, the wall-clock interval), PMC_ENABLE stayed `dff3d113`, PFB 0x100200/04/0c unchanged. The POST state survives VFIO; `reset_method` need not be cleared | kernel log (`vfio-pci 0000:01:00.0: resetting`, `unlocked secondary bus reset`), `nv50tool info`, 2026-11-01 and 2026-11-06 |
| Because the core survives, every VM start POSTs a card that still holds the last session's engine state, and every guest restart's VxD brings the engines up over the previous boot's state; six restarts in a row with the GDI channel open worked | VM restarts, 2026-11-02 |
| The option ROM POSTs a warm card (POSTed before by firmware, nouveau or an earlier VM) as well as a cold one, provided nothing else answers the VGA I/O range. With the host iGPU's I/O decode on (PCI COMMAND `0407`; i915 reports "decodes=none" to the VGA arbiter, so the arbiter never turns it off), the ROM read Intel's values from 0x3c0-0x3df and looped (warm card with a monitor) or ran into empty memory (KVM "emulation failure" at EIP 0xa0000 / 0x9ffff); with `setpci -s 00:02.0 COMMAND=0406` the same ROM finished and GRUB printed the mode list 12 s after start. `tools/vm/igpu-vga.sh` does this around every VM run | QEMU trace, lspci during a run, 2026-11-01 (docs/environment.md has the procedure) |
| While stuck, the ROM made progress (no single tight loop): bursts of ~250k VGA register reads (0x3cc, CR22, CR4B), BAR5-window accesses to PMC, PFB/PLL and PTIMER, then PDISPLAY 0x619xxx/0x61cxxx, DAC 1 (0x61a804/808/80c/868) and 0x619e48 | 40 s QEMU trace (x-no-mmap, vfio_region_*/vfio_vga_*), 2026-11-01 |
| After a VM session the VxD's BAR setup stays: 0x1704 = `4003fee0`, 0x1708 = `80000422`, 0x170c = `80000420` (BAR1 DMA object and BAR3 VM). Linux tools then read VRAM through the VxD's mappings (`vram-test`: 243712 mismatches); CR00/CR1A are set, so the POST guard rightly reports the card POSTed, and `post --force` does not help. `nv50_core_open` resets 0x1708/0x170c to 0 when set (as `nvkm_bar_fini`): `vram-test` 0 mismatches, `make hw-test` passes after a VM session without a host reboot | `nv50tool`, 2026-11-08 |
| After nouveau unbinds: 0x1708 = 0x170c = 0 (BAR1/BAR2 VM off, `bar/nv50.c:61/:81`), 0x1700 = `00003fd0`. nouveau's unbind logs `fifo: CACHE_ERROR - ch 1 [(udev-worker)] subc 4` for methods 0x0000 (data 0x74c1), 0x0180, 0x0184, 0x0188: its own kernel channel on its way out. The card then sits on vfio-pci in D0 | kernel log, `nvapeek`, 2026-11-01 |
| nouveau's bind after a VM session re-initialises the card for Linux: `make hw-test` passes `info` and `vram-test` (0 mismatches) without a host reboot | 2026-11-08 |
| A display engine wedged busy (0x610200 = `0x8f0d0008`) recovers through `nv50tool --force post` to the VBIOS's idle state (0x610200 = `0x48000008`, 0x610030 = 0, 0x610010 = 1); a native mode set after that completes but stays dark until the VBIOS's x86 display init (a VM start) has run (`docs/hw/display.md`) | 2026-11-08 |
| D3hot: the host boots with `vfio-pci.disable_idle_d3=1` so vfio-pci never powers the idle card down to D3hot. A precaution for the POST state, not a measured need: no D3hot transition has been observed or tested | docs/environment.md, docs/history/handover.md §4.4 |

## Clocks

`nv50tool clocks` (read only; `core/clk.c` is nouveau's `nv50_clk_read`
for 0x92, the levels from `bios/perf.c nvbios_perfEp`; `test_clk` checks
the decode against values worked by hand), card on vfio-pci after VM
sessions, 2026-11-09:

| Clock | Registers | MHz |
| --- | --- | --- |
| crystal | strap `9f42949a` | 27 |
| reference PLL | 0xe81c = `00032001` | 108 |
| (0xc040) | `2c801c33` | |
| core (nvpll) | 0x4028 `80010000` / `00002505` | **399.6** |
| shader (spll) | 0x4020 `80010000` / `00001e02` | **810.0** |
| memory (mpll) | 0x4008 `90596400` / `00002505` | **399.6** |
| vdec / host / dom6 | | 199.8 / 277.78 / 416.67 |

- These are the VBIOS's boot clocks. Its 3D level (pstate 0f) is 760 /
  1836 / 1150 MHz, which NVIDIA's driver selects (the reference GTS 250
  is 738 / 1836 / 1100). At boot clocks the GPU runs at 53 % of its 3D
  core clock, 44 % of the shader clock and 35 % of the memory clock.
- Memory bandwidth at the boot clock: 256 bit at 399.6 MHz GDDR3 =
  25.57 GB/s peak; the measured 2D and 3D fill rates sit at 22.5-23.3 GB/s
  (`docs/hw/3d.md` "Bandwidth"). At the 3D level it would be about 70 GB/s.
- Nothing in nvlegacy reclocks, and nouveau does not reclock a G92 either
  (`g84_clk_new` allows it from 0x94). **Owner's decision 2026-11-09: the
  card stays at its boot clocks** (compatibility and stability first);
  reclocking, GDDR3 memory above all, is out of scope unless reopened.
- `nv50tool clocks` and the VxD's CLOCKS_GET report them; the HAL's
  profile summary prints them.

## Thermal and fan

### What the VBIOS does

- The fan PWM is PWM 0 on GPIO 4: 0xe100 = `0x5910` (GPIO 4 in PWM mode,
  bit 4; bit 20 clear), divisor 0xe114, duty 0xe118 with bit 31 as the
  write trigger (it reads back clear). nouveau's `therm/nv50.c`, rnndb
  `io/pnvio.xml` `GPIO_MODE_0`, `PWM[].DIVISOR/DUTY`.
- After POST: period 4155, duty 3033 = 73 %, fixed; nothing under Win98
  changed it before `core/therm.c` (QEMU `xp` on BAR0 0xe114/0xe118,
  2026-11-06). Rounded, 3033 of 4155 is 73 %; nouveau truncates it to 72.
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
- Modes (verified in the VM 2026-11-09): **auto** (the curve; boot logs
  `therm: ... 73 % now`, `fan mode auto`, then 27 % at 39 C), **fixed N**
  (a floor under the curve, raised to the VBIOS's 27 % minimum: `nvset fan
  fixed 40` -> `fan 40 % (target 40 %, fixed 40 %, reached)`; over VFIO
  `fixed 40` stepped 27 -> 40 % in 2.5 s, duty 0x67e of 4155), **do not
  control** (the PWM put back as the VBIOS left it and never touched
  again: `do not control: ... 73 % (period 4155, duty 3033), not driven
  from now on`; `nvset fan auto` returns to 27 %).

### Diff against nouveau (rule 5, 2026-11-09)

Card bound to nouveau (`nvlegacy-gpu-bind nouveau`, host kernel 7.0), read
with `nvapeek` and hwmon; dump `ref/dumps/2026-11-10-nouveau-fan.txt`
(the usual ranges plus PNVIO 0xe000-0xefff and PTHERM 0x20000-0x20fff).

| | nouveau | ours (`nv50tool therm auto\|fixed N\|vbios [s]` over VFIO) |
| --- | --- | --- |
| PWM period (0xe114) | computes `pwm_clock / pwm_freq` and writes **4166** (0x1046): 0x410c = 2, 0xc040 = `0x2c801c33` bit 23 -> 100 MHz >> 2 x 10 / 24 / 2500 Hz | keeps what it finds: **4155** after POST (4166 when nouveau wrote it before) |
| duty formula | `(divs x percent + 99) / 100`, written with bit 31 | the same: 27 % = 0x462 of 4155 (1122), 0x465 of 4166 (1125, nouveau's own value) |
| duty values seen | 48 % = 2000 (0x7d0), 33 % = 1375 (0x55f), 27 % = 1125 (0x465) | 27 % = `0x80000462` at 44 C |
| 0xe100 | `0x5910` unchanged | unchanged |
| step rate down | 73 -> 48 -> 33 -> 27 % within 10 s: its 1 s therm poll calls `nvkm_fan_update` each time, so the VBIOS's 2500 ms slow-down does not hold | 3 % per 2.5 s |
| first bind on our 27 % | reads 27 %, AUTO target at 48 C, writes nothing (the duty already matches); hwmon pwm1 27, pwm1_enable 2 (AUTO), pwm1_min 27, max 100 | |
| thermal alarms | 0x20480 = 0x6e (110 C shutdown), 0x204c0 = 0x69 (105 C critical), 0x204c4 = 0x5a (90 C fan boost), 0x20414 = 0x5f (95 C downclock); hwmon auto_point1 90 C, max 95, crit 105, emergency 110 | **not programmed** (they raise PBUS interrupts we do not handle); the polled curve goes to 100 % from 90 C |

The only difference is the period: 0.3 % of the frequency, no difference
in duty. After the checks the card was put back at the VBIOS's power-on
values (period 4155, duty 3033) with `nv50tool poke`.

## MMIO quirks

- **Reads in PFB 0x100000-0x100fff can raise PBUS MMIO read faults.**
  Reading nv50tool's dump ranges under nouveau logged `bus: MMIO read of
  ... FAULT at 1000xx` (`bus/nv50.c:63`, rate-limited to 10 lines) at
  0x100010, 0x100044-0x100064, 0x100050, 0x100060, 0x100070, 0x10008c,
  0x100094, 0x1000a4, 0x1000bc, 0x1000d0, 0x1000e8, 0x100100 over two
  runs. The log is a sample: the handler reports the address latched in
  0x9084 when it runs. A faulting read returns 0; nouveau acks 0x1100
  bit 3 and kmscube ran normally afterwards. All 38912 registers of the
  ranges read without an nva error (`nvapeek`, 2026-11-01).
- A register read through the VxD (REG_PEEK) costs 1.35 us in the VM
  (2026-11-02). A CPU read of VRAM through BAR1 costs about 1.3 us per
  32-bit read under VFIO, i.e. about 3 MB/s (gdibench, 2026-11-02).
- The display engine's VGA CRTC mirror (0x619400 + index) takes byte
  writes only as part of a dword, clobbering the dword's other three
  registers: `docs/hw/display.md`.
- The PFIFO channel control area takes 32-bit accesses only; two 16-bit
  stores to IB_PUT hang the pusher: `docs/hw/bringup.md`.

## BAR1 write-combining

- Windows 98's MTRR.VXD (VxD 004Ah, `MTRRSetPhysicalCacheTypeRange`
  FRAMEBUFFERCACHED, as display drivers use it) answers
  STATUS_NOT_SUPPORTED (`c00000bb`) in the VM (2026-11-02; QEMU's
  `pentium3` CPU model on the Intel i5-3470 host). The day's log blamed
  "this AMD host", which was wrong: the host is Intel. Why MTRR.VXD
  refuses is open (open-points.md); on bare metal it may work.
- nv50core.vxd therefore sets PAT entry 4 to WC and bit 7 (PAT) in BAR1's
  4 KB PTEs, after checking that each PTE maps BAR1's physical page (page
  directory through CR3 and `_MapPhysToLinear`). The PAT MSR read
  `0007010600070106` before (entry 1 already WC, not the reset value WT).
- Effect (gdibench at 1024x768x32, the DIB engine drawing): CPU writes
  into VRAM from about 100 MB/s to about 2.9 GB/s (a 512x512 fill 10.3 ms
  -> 360 us, 726 Mpix/s); reads stay uncached (about 3 MB/s). Details per
  operation: `docs/hw/2d.md`.
- **The VBE modes' linear framebuffer is not in BAR1** but at BAR3 +
  16 MiB (`docs/hw/display.md` "Framebuffer address"), which a DOS
  program maps itself: uncached, 40 ns a byte written (VM, `VBEPACE`'s
  phase `m`, 2026-11-19). Since 2026-11-19 the VxD asks MTRR.VXD for
  write-combining over BAR3's upper 16 MiB as well (`core/os/win9x_vxd.c`
  `lfb_write_combine`; `LfbWC` 0 in the settings key: not) and logs the
  CPU's MTRRs. On the test PC MTRR.VXD takes BAR1's range (`bar1:
  write-combining through MTRR.VXD`, 2026-11-19); in the VM it refuses
  both (the VM's MTRRs: 8 variable ranges, default type 6, range 0
  uncached from `80000000`). On the test PC it refuses this one
  (`c0000001`: the firmware has an uncached range over
  `f0000000`-`ffffffff`), so the VxD falls back to PAT on its own
  mapping of those 16 MiB, which is the mapping a DOS program gets
  (VM: rows 0.8 ns a byte instead of 42; columns 39 as before, one
  write-combining buffer evicted a byte; `docs/hw/display.md` "Release
  and DOS boxes"). Not yet measured on a PC.
- vmdisp9x's vesamini logged "MTRR write-combining over the LFB" on this
  host (2026-11-01). How it got there while MTRR.VXD refuses, and whether
  guest MTRRs take effect at all under nested paging, was not checked.

## nouveau reference material (rule 5)

| File (`ref/dumps/`) | What |
| --- | --- |
| `2026-11-01-after-modeset.txt` | `nvapeek` after nouveau set 1024x768 on the analog monitor |
| `2026-11-01-after-3d.txt` | after `kmscube -D /dev/dri/card1` (Mesa 26.0.8, renderer "NV92", OpenGL ES 3.0, the cube on the analog output); against after-modeset: 600 PGRAPH, 135 PDISPLAY, 5 PFIFO, 5 PTIMER, 2 PBUS, 1 PFB registers differ |
| `2026-11-01-nouveau-bind-warm.trace.xz` | complete mmiotrace of nouveau binding a warm card plus kmscube, with phase marks (2066279 events, 0 overrun, 0 dropped); `docs/hw/bringup.md` compares against it |
| `2026-11-01-vbe-modes.txt` | the VBE mode list (GRUB `videoinfo`) |
| `2026-11-08-nouveau-dac-clone.txt` | nouveau driving DAC2 from head 1 at 1920x1200 |
| `2026-11-08-nouveau-tmds.txt` | nouveau driving TMDS to the capture card at 1080p60 (cited by `core/tests/test_disp.c` and `docs/hw/display.md`; **not committed yet**: it exists only in the working checkout where it was taken) |
| `2026-11-08-ms2130-edid.bin`, `2026-11-08-ev2436w-edid.bin` | the two sinks' EDIDs |
| `2026-11-10-nouveau-fan.txt` | nouveau driving the fan, PNVIO and PTHERM included |

## Open

- The exact set of addresses that raise a PBUS MMIO read fault, and what
  `nv50tool dump` should do about them (skip, or read and ack 0x1100
  bit 3). Over VFIO nobody acks: read 0x9084 after each register.
- Garbled output from the card's VM POST on with the host's iGPU as the
  primary display after a cold boot (card A, on the capture card and on
  the monitor, DVI and VGA); clean with the host BIOS set to "Init Display
  First: PEG" (2026-11-06). Card B on IGP first after a warm host reboot:
  clean (2026-11-14); after a power-off not yet tried. Every VM start bus-resets the card and the
  ROM re-POSTs it, so the setting can only matter through what the host
  firmware does to the card before the VM starts. Not explained.
- Whether a card nouveau never touched since power-on behaves the same
  under vfio's bus reset. Card B cold after a warm host reboot (nothing
  bound but vfio-pci, PMC_ENABLE `40030000`) came up in the VM normally
  (2026-11-14); after a power-off not yet observed.
- D3hot: unobserved; the precaution stays.
- Reclocking: out of scope by the owner's decision (above).
- The VBIOS's trip-point tables are not driven, and nouveau's hardware
  thermal alarms are not programmed (no PBUS therm interrupt handler).
