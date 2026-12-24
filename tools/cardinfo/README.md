# tools/cardinfo: the card-information package

A card-information package tells what W98NV50 needs for a graphics card
we do not have. Its owner runs a program that reads the card and sends
us the package. Then `check` gives the verdict: supported as is,
needs its PCI ID, needs porting, or out of scope. The plan is [docs/plans/tesla.md](../../docs/plans/tesla.md)
section 3.

Two programs make the package from the same code: `NV50INFO.EXE`
under plain DOS, the one a card's owner runs
([tools/dos/README.md](../dos/README.md)), and `nv50tool report` over
VFIO on Linux.

| File | What |
| --- | --- |
| `report.c`, `report.h` | the report: the register walk, the VBIOS images, REPORT.TXT, REGS.TXT, PCI.TXT and the ZIP, behind a backend. Portable C (rule 2) |
| `biosinfo.c` | BIOS.TXT: the analysis of the VBIOS image on the PC that read it. Portable C |
| `pkg.c`, `pkg.h` | a growing text buffer with a small `printf`, CRC-32, SHA-256 and the stored ZIP writer. Portable C |
| `core_os.c` | the `os_*` functions the core files need, for a program that is not the driver (the DOS program, the Watcom test), and `ci_os_log_sink` for the core's log lines |
| `regdecode.c` | `check`'s second decoder: a package's registers loaded into the fake card, read by the core |
| `check` | the host side: unpacks a package, checks it, gives the verdict and says when to ask for the firmware |
| `ref/8800gt/`, `ref/gts250/` | the GeForce 8800 GT's and the GeForce GTS 250's REGS.TXT and PCI.TXT, the references `check` diffs against |
| `tests/test_cardinfo.c` | CRC-32, SHA-256, the ZIP and the report on a synthetic board: the writes of the PROM read and of each switch counted, BIOS.TXT of a synthetic image with its scripts, an unported opcode, a DCB nouveau repairs by subsystem, the runtime copy with its thermal table overwritten, and NV50INFO's screen lines (GCC and Open Watcom) |
| `tests/test_check.py` | the ZIP read back by Python, `check`'s verdicts (the XFX GTS 250 1682:2605's DCB fixup among them) and requests from BIOS.TXT, the runtime copy's package, the nearest reference, `--rom`, a format 1 package, its refusals of hostile packages and of a hostile BIOS.TXT. With the owner's images, `bios-info` against `bios-trace`, `dcb` and `fanctl`. With local packages (`NV50_TEST_PACKAGES`, else `tmp/`), NV50INFO's screen lines of each |

## Making a package

Under plain DOS, from the program's folder (the kit's `CARDINFO\`, or
`NV50INFO-<version>.zip` alone, docs/build.md "`make baremetal`"):

    NV50INFO [/DEV bb:dd.f] [/Q] [switches]

Plain DOS is the F8 menu's "Command prompt only", a boot disk or a DOS
stick, each after a POST. After Windows' "Restart in MS-DOS mode" the
program hangs before its first line: Windows leaves CR0.TS set, and
DOS/32A's FPU probe loops on it
([docs/ddi/runtime.md](../../docs/ddi/runtime.md) section 13).

On Linux, with the card on vfio-pci:

    flock -w 60 tmp/card.lock build/nv50tool report --out DIR [switches]

**A card nothing has POSTed** (PFB off in PMC_ENABLE, as a UEFI host
with its own graphics leaves it) is read no further than PMC and
PTIMER: on such a card a read of the wrong unit can hang the PC
([docs/hw/basics.md](../../docs/hw/basics.md) "POST and reset
behaviour"). The report then skips the PROM and the switches, and its
verdict is "not known yet". `check` answers such a package with "not
known". POST the card first: make it the PC's display card, or on
Linux run `nv50tool post` or start the VM.

Each writes `NV50INFO/`, `NV50INFO.ZIP` and the images in
`NV50INFO/FIRMWARE/`, NV50INFO.EXE beside itself, nv50tool into `DIR`. nv50tool maps BAR0 without write access unless a
writing switch is given and leaves the bus master bit off. `nv50_core_open` never runs.

## What the package holds

Plain ASCII files with 8.3 names in capitals, in this order in the ZIP:

| File | What |
| --- | --- |
| `REPORT.TXT` | every decoded fact, for people: the PCI IDs and whether the driver's INF has them, the BARs, the PCIe link, the bridge, the primary VGA, BOOT0 and the chip, the state flags, the units in 0x1540 and the context program the core generates for them (words, context size, whether the mask is confirmed), VRAM and its type, the clocks and the performance levels, PTHERM's divider, the sensor, the display engine's state, the VBIOS images, BIOS.TXT's findings in short and the tables (DCB outputs, connectors with their hotplug lines, I2C ports, GPIO, external devices, the thermal table and the fan, the performance table, the PLL limits, the display scripts, the RAM configurations), the switches used, a SHA-256 line per other file, the read count |
| `REGS.TXT` | the registers read, one `aaaaaa vvvvvvvv` line each, grouped by `# range` lines. A `# skipped` line says why a range was left out |
| `PCI.TXT` | the card's config space (256 bytes) and its bridge's first 64 bytes |
| `BIOS.TXT` | what the VBIOS image holds, for `check`: the section "BIOS.TXT" below |
| `VBE.TXT` | NV50INFO.EXE's VBE answers: 4F00h, 4F01h for each mode, the mode in use |
| `EDIDn.BIN` | the monitor's EDID on I2C port n, with `/EDID` |

No user or machine name is in it, and no image. The images go beside
the ZIP, into `NV50INFO/FIRMWARE/`:

| File | What |
| --- | --- |
| `PROM.ROM` | the VBIOS read from PROM, with config 0x50 bit 0 (the ROM shadow) clear: the report clears a set bit for the read (below) |
| `C0000.ROM` | the copy at C0000h, read only on the primary VGA, when the backend reads system memory. It is the VBIOS's runtime image, not the image itself ([docs/hw/basics.md](../../docs/hw/basics.md) "Image") |
| `README.TXT` | for the card's owner: this is your card's BIOS, keep it, it is not in the ZIP, we may ask you for it in your issue |

The image is the card maker's firmware, and the package goes to a
public issue. So the image stays on the owner's PC. The report reads
in it what `check` needs and writes that to BIOS.TXT. When BIOS.TXT
shows something unexpected, `check` says so, and we ask that owner for
the image in the issue. `check --rom FILE` then takes it.

The images and BIOS.TXT stay out of git: BIOS.TXT is drawn from
NVIDIA's firmware too, the rule of
[docs/hw/basics.md](../../docs/hw/basics.md) "Image". REPORT.TXT stays
out as well. A reference in `ref/` is a card's REGS.TXT and PCI.TXT
alone, from `NV50INFO /Q` in plain DOS: the VBIOS's POST and its text
mode, what a card owner's package holds.

| Folder | Card | Run |
| --- | --- | --- |
| `ref/8800gt/` | the GeForce 8800 GT, 10de:0611 | in the VM. The BAR channel (0x1704) is the one Windows left, which no POST clears |
| `ref/gts250/` | card A, the GeForce GTS 250 10de:0615 1462:1543 | on the test PC, a real PC, in MS-DOS mode after a restart: "after POST only" (2026-12-15) |

The state flags read "after POST only" when the card is as the PC's
BIOS left it. "a driver has run" names the driver's state that is
there: PGRAPH on in PMC_ENABLE, BAR1 or BAR3 in VM mode, a BAR channel
in 0x1704. A BAR channel alone reads "after POST, but a driver ran
before": neither a POST nor the VM's bus reset clears 0x1704, so in the
VM every report after a Windows session shows it
([docs/hw/basics.md](../../docs/hw/basics.md) "POST and reset
behaviour").

**What a driver's earlier run changes.** Three packages of the GeForce
8800 GT in the VM: the reference (`ref/8800gt/`, "Command prompt
only"), and two taken after Windows' "Restart in MS-DOS mode" with the
hang above worked around (`docs/testing.md` 3.2.18), one after Windows
on its standard VGA driver, one after W98NV50 (2026-12-15):

| Registers | After POST | After the VGA driver | After W98NV50 |
| --- | --- | --- | --- |
| PMC_ENABLE | `c0110111` | `c0110111` | `dff3d113`: PGRAPH and PFIFO on |
| PBUS 0x1700, 0x1704 | `1ff0`, a BAR channel | the same | `1fe0`, the same channel. BAR1 and BAR3 linear in all three |
| PTHERM 0x20044, 0x20444, PNVIO 0xe614, 0xe620, 0xe800, 0xe804 | the POST's | the same | the driver's |
| PDISPLAY | the VBIOS's text mode | the same: 142 registers differ (counters, CRCs, timings) | 250 differ: the core channel running (0x610200 `0d07001b`), the DACs, SORs, PIORs and VPLL0 as the driver left them |
| VBE modes (4F00h) | 30 | 30 | 19: none above 800x600 |
| 0x1540, PFB and VRAM, the PLLs, PCI.TXT, PROM, BIOS.TXT | equal | equal | equal |

So every fact `check` judges, the IDs, the unit mask and its context
program, the VBIOS from PROM, VRAM and the clocks, is the same, and so
is the verdict. Only the state line, PMC_ENABLE and the display differ,
and NV50INFO's last screen adds a plain note for "a driver has run".
REPORT.TXT ends its findings with a section "Verdict" of one line for
the person at the screen (`rep_verdict` in `report.c`): supported,
worth a try with the second INF, no entry for the ID, not yet (another
chip, or init opcodes that are not ported), or no card for the driver.
It judges the IDs, the chip and the init scripts only. `check`'s
verdict is the one a maintainer answers with.
Some 3600 more PDISPLAY registers read an open-bus value (`ffffff02`,
`ffffff04`, `00000004`) that changes from run to run.

**The format** is version 2. The first line of REPORT.TXT is
`NV50INFO report, format 2`, the first line of REGS.TXT, PCI.TXT and
BIOS.TXT `# NV50INFO REGS format 2`, `# NV50INFO PCI format 2` and
`# NV50INFO BIOS format 2`. A change that an older `check` would
misread raises `CI_FORMAT` in `report.h`. Format 1 had no BIOS.TXT and
carried PROM.ROM and C0000.ROM in the ZIP. `check` reads both.

## BIOS.TXT

BIOS.TXT holds what the report finds in the VBIOS image, in a form
`check` reads back. `biosinfo.c` writes it, on the card's PC and with
`nv50tool bios-info --rom FILE` for an image on the host. The image it
analyses is PROM's. With the copy at C0000h alone (under Windows with
`/WIN`, or when the PROM read fails) it decodes the tables the copy keeps intact (DCB,
connectors, I2C, GPIO, external devices, PLL limits, display scripts,
RAM configurations) and judges none of the others: the init scripts,
the thermal table, the fan and the performance table read "not judged:
runtime copy" ([docs/hw/basics.md](../../docs/hw/basics.md) "Image").

Lines of `key value...`, lowercase keys, hex without `0x`, grouped in
sections. A line `# ...` is a comment.

| Section | What |
| --- | --- |
| `[read]` | each image read: `prom` and `c0000` with their size and SHA-256 or `none` and why, and `differ N of M first OFF` between them |
| `[image]` | the image analysed: `source` (PROM, C0000h, file or none), `chipset`, `size`, `sha256`, an `image` line per image in its chain (offset, size, code type, last, checksum, PCIR IDs and class), `version`, `date`, a `string` line per BIT 'S' string (sign-on, version, copyright, OEM, vendor, product, revision) |
| `[bit]` | the BIT header and an `entry` line each (id, version, length, offset), `bmp` when there is no BIT |
| `[tables]` | the tables decoded, the text of REPORT.TXT and `nv50tool dcb`: DCB, connectors, I2C, GPIO, external devices, thermal table, fan, VPLL limits, performance table, PLL limits, display scripts, RAM configurations. On a board whose DCB nouveau repairs by its subsystem ID the DCB entries are the repaired ones, then a `DCB repaired for` line and the ROM's own as `ROM n:` lines |
| `[hex]` | the same tables as bytes: a `block NAME OFF LEN` line with the table's version, header size, count, entry length, whether the core parses that version and whether the driver needs it, then `hex OFF` lines of 32 bytes. On the runtime copy the performance, thermal and fan tables are `block NAME OFF 0 not-judged runtime-copy`. No x86 code and no init-script bytes. `selfcheck` says whether these bytes alone decode to the same `[tables]` |
| `[scripts]` | the init scripts walked with the core's interpreter in a dry run: the init table's scripts, the unknown script, the display scripts and every SUB_DIRECT and SUB target. A `script` line each (offset, where it comes from, opcodes, `done` or where and why it stopped), a `census` line each (opcode:count), an `opcode` line per opcode met (name, count, ported or not), an `unported` line per unported opcode with its script and offset, the conditions, I/O conditions and straps they branch on with their uses, the I2C writes by port and address |
| `[writes]` | the scripts' writes to the registers the driver cares about (0x1540, PTHERM 0x20000-0x20fff, the GPIO and PWM registers, config 0x50): script, offset, opcode, register, mask, value, and the condition it depends on |
| `[patterns]` | what the driver special-cases: THERM_EVENT_DETECT and PTHERM's input 1 (`core/therm.c`, the 8800 GT's), the fan, an ADT7473 and its script |
| `[summary]` | the image, the scripts in numbers (scripts, opcodes, distinct, unported, stopped), the selfcheck, the thermal finding, `end` |

The 8800 GT's BIOS.TXT is 24 KiB: 80 scripts, 557 opcodes, 29
distinct, none unported.

## What is read and what never is

The walk reads the ranges of docs/plans/tesla.md section 3.1. A guard
in `report.c` refuses every address of section 3.3 whatever the walk
asks: PFIFO, PGRAPH, PCOUNTER, PDAEMON, PRAMIN and the upper half of
BAR0, the PCI mirror, PFB beyond its named registers, the fuses
without `/FUSE`, PROM while the shadow is on. A unit that PMC_ENABLE or
0x154c switches off is skipped. A BOOT0 of 0 or ffffffff, or a chipset
outside the NV50 family, stops the walk after that one read. The
package still holds PCI.TXT.

## The switches

Without a switch the report reads the card and writes one thing only.
When config 0x50 bit 0, the ROM shadow, is set, PROM reads garbage, and
the VBIOS's POST sets it, so in plain DOS it is set. The report clears
the bit for the PROM read, writes the old value back and reads it back,
as nouveau's `nvkm_pci_rom_shadow` does around its PROM read at every
start. REPORT.TXT's "ROM shadow" line gives the old value and what it
reads after. If that differs, a WARNING line at the top of REPORT.TXT
and NV50INFO's last screen say so. Over VFIO the bit reads clear and
nothing is written. Each switch adds writes, and REPORT.TXT lists the
switches used.

| Switch | What it does | Writes |
| --- | --- | --- |
| `/FUSE` | reads the fuses (0x21000), for the sensor's calibration bit 0x1a8 | sets 0x1084 bit 11 around the reads, then the old value |
| `/BARSIZE` | sizes the BARs and the ROM BAR by writing ones. The Linux backend knows the sizes without it | config 0x04, the BARs and 0x30, each put back |
| `/DACSENSE` | load detection on each DAC of the DCB, as nouveau's `nv50_dac_sense` | the DAC's power and load registers, put back |
| `/I2C` | probes the thermal chips' addresses on each bit-banged I2C port | the port registers |
| `/EDID` | reads 128 bytes (and one extension) at 0x50 on each port | the port registers |
| `/DEEP` | all of the above | |

nv50tool also takes them as `--fuse` or `-fuse`, in any case.

`/WIN` is NV50INFO's test switch, not in its usage text: it goes on
in a Windows 9x DOS box, where a driver owns the card. Then PROM is not
read and nothing is written without a writing switch.

## How check is used

    tools/cardinfo/check [--tools DIR] [--build DIR] [--work DIR] [--rom FILE] PACKAGE

PACKAGE is an `NV50INFO.ZIP`, an `NV50INFO` folder or the folder that
holds one. `check` treats it as untrusted. It unpacks it with Python's
`zipfile` into a new folder under `tmp/cardinfo/` and refuses a package
with an absolute path, `..`, a name that is not `NV50INFO/` and an 8.3
name, a link, an entry above 1 MiB, more than 64 entries, a missing
REPORT.TXT, REGS.TXT, PCI.TXT or (format 2) BIOS.TXT, or a file whose
SHA-256 is not the one in REPORT.TXT. A `FIRMWARE` folder in the
package is left unread. Nothing from the package is executed. BIOS.TXT
is read line by line against fixed patterns with size limits: a line
that does not match is counted and left out, a file that is not
printable ASCII, too long or of another format is refused. Images and
image bytes are parsed only by our tools, built with
`-fsanitize=address,undefined` into `build/cardinfo/asan` (`--tools
DIR` takes the tools in DIR as they are).

Then one line per step, its details below it:

1. the checksums, the tool, the switches, the state, the chip from
   BOOT0, the PCI ID against the INF, the kit's second INF
   (`TRY\NV50TRY.INF`, the cards `core/board.c` marks not confirmed)
   and pci.ids;
2. the unit mask: the context program the core generates for it on the
   fake card loaded with the registers (`regdecode`), its words, its
   context size and non-zero words, and whether the mask is confirmed
   on a card ([docs/hw/ctxprog.md](../../docs/hw/ctxprog.md)
   "Confirmed masks"), or why the core refuses it. A mask that is not
   confirmed adds a note;
3. the VBIOS, from BIOS.TXT: the image and its strings, the tables'
   versions (a table the driver needs in a version the core does not
   parse needs porting), the DCB outputs and I2C ports against what
   `core/disp` drives, the init scripts' census (an unported opcode or
   a walk that stops needs porting), the writes to 0x1540 and PTHERM,
   the thermal input and the fan. `[hex]` goes back into an image of
   zeros that `nv50tool dcb`, `fanctl`, `hpd-state` and `clocks`
   decode again (with `--subsys` when the sender's tables are repaired
   ones): a decoding other than the sender's is reported, not
   fatal. Then nouveau's DCB fixups by subsystem ID: one the driver
   does not apply needs porting. With the copy at C0000h alone the
   init scripts, the thermal table, the fan and the performance table
   are not judged (`fanctl` and `clocks` do not run), and the verdict
   ends in ", as far as the runtime copy shows: ask for a run in plain
   DOS". A format 1 package is judged from its image, as `--rom`
   below;
4. the registers decoded by the core on the fake card (`regdecode`):
   the card gate, VRAM, the crystal and the clocks, beside the report's
   own lines for the RAM, the partitions, PTHERM's divider, the sensor
   and the VBE address, and a diff against the nearest reference in
   `ref/`: the same device's, else a card's of the same chipset with
   the same unit mask (0x1540), else one of the same chipset. The diff
   leaves out the registers that move by themselves (PTIMER, the
   sensor, the GPIO levels in 0xe100) and goes to REGS.DIFF in the work
   folder;
5. the verdict.

The verdict follows, for example `verdict: supported as is`. When
BIOS.TXT shows something the driver does not expect, a last line names
it: `ask for the firmware: <reasons>`. The reasons are an unported
opcode, a walk that stops, a needed table in a version the core does
not parse, a thermal input the driver does not know, a checksum that is
not 00, a PCIR ID that is not the card's, and BIOS.TXT's hex that our
parsers decode differently or that is not consistent.

`--rom FILE` takes the image when its owner sent it. `check` compares
its SHA-256 with BIOS.TXT's (the whole file, or its first `size`
bytes), runs `nv50tool bios-info` on it and compares that with the
package's BIOS.TXT (BIOS-ROM.TXT in the work folder), and runs the
image checks: `bios-trace` and its census, `dcb`, `fanctl`,
`hpd-state` and `clocks` with `--rom`, `test_bios`, `test_clk` and
`test_therm` with `NV50_TEST_ROM`. With the matching image the request
falls away.

CHECK.TXT in the work folder holds the whole output. The exit status is
0 with a verdict, 1 when a sanitizer fault makes it unsure, 2 for a
refused package.

## The backend interface

`ci_report(be, switches, &result)` in `report.h` does the work. A
backend fills `struct ci_backend`:

| Member | Must | What |
| --- | --- | --- |
| `rd32(ctx, off)` | yes | a 32-bit read of BAR0 at `off` |
| `pci_rd8(ctx, bus, dev, fn, off, &v)` | yes | a config byte of any function (the bridge is found by a scan), nonzero when it cannot |
| `file(ctx, name, data, len)` | yes | writes `NV50INFO/<NAME>`, then `NV50INFO.ZIP`, then `NV50INFO/FIRMWARE/<NAME>` (the folder made by the sink). A nonzero return sets `sink_error` |
| `tool`, `environment`, `time` | yes | the program and version, the OS and how the card is reached, the local date and time (also the ZIP's) |
| `bus`, `dev`, `fn` | yes | the card's address |
| `sysmem_rd(ctx, phys, buf, len)` | no | physical memory, for C0000h. Without it there is no C0000.ROM |
| `bar_size(ctx, index, &size)` | no | a BAR's size when the OS knows it (index 6 is the ROM BAR). Without it only `/BARSIZE` sizes them |
| `primary_known`, `primary_vga` | no | whether the card is the primary VGA, when the OS knows. Otherwise the bridge's VGA forwarding decides |
| `vbe_physbase` | no | the VBE linear framebuffer's address (4F01h's PhysBasePtr), 0 when unknown. The report compares it with BAR3 + 16 MiB |
| `sleep_us(ctx, us)` | for `/DACSENSE`, `/I2C`, `/EDID` | a delay |
| `wr32(ctx, off, v)`, `pci_wr32(ctx, off, v)` | `wr32` for the switches, `pci_wr32` also for the PROM read | BAR0 and config writes. Without `pci_wr32` nothing is written, and with the ROM shadow on PROM is not read |
| `extra_text`, `extra_files`, `n_extra_files` | no | REPORT.TXT's "Backend" section and more files for the package |

The code links with `core/clk.c`, `core/therm.c`,
`core/bios/tables.c`, the init-script interpreter `core/bios/init.c`
with `core/bios/devinit.c` and `core/disp/i2c.c`, and the context
program generator `core/grctx_nv50.c` and `core/grctx.c`, which need
`os_log`, `os_memset`, `os_lock`, `os_unlock` and `os_sleep_us`.
`core_os.c` has them for a program that is not the driver. Its
`os_log` prints errors and warnings to stderr, or hands them to the
function `ci_os_log_sink` names. `nv50tool`'s backend is
`tools/linux/report_vfio.c`.

**The DOS backend** is `tools/dos/nv50info/nv50info.c` (`NV50INFO.EXE`,
Open Watcom and DOS/32A as `tools/dos/lfbtest`):

- It refuses a Windows DOS box: INT 2Fh AX=1600h returns AL other than
  00h or 80h there, and Windows NT's NTVDM has the true DOS version
  5.50. `/WIN` goes on in a Windows 9x DOS box for our tests: the
  environment line says so, and `driver_running` keeps PROM unread and
  config 0x50 unwritten.
- PCI BIOS (INT 1Ah B10Ah, one dword cached) for `pci_rd8`, B10Dh for
  `pci_wr32` (not under Windows). A scan of
  every function on every bus up to the last one the BIOS or a bridge
  names finds the display-class NVIDIA functions: one package each, or
  the one `/DEV bb:dd.f` names.
- BAR0's 16 MiB mapped with DPMI 0800h for `rd32` and, with a writing
  switch, `wr32` (none when the BIOS left BAR0 without an address or the
  memory decode off), the first MiB of linear memory for `sysmem_rd`.
- The VBE facts (4F00h, 4F01h on every mode, 4F03h) as `extra_text`
  lines and `VBE.TXT`, and `vbe_physbase` when the video BIOS at C0000h
  is the card's (its PCIR ID). Not asked under Windows.
- `file` writes `NV50INFO\`, `NV50INFO.ZIP` and `NV50INFO\FIRMWARE\`
  beside the program (argv[0]'s folder), so a stick or floppy carries
  the package back, the second card's as `NV50INF2`, after a check for
  2 MiB free a card. The last screen says that the card's BIOS is in
  FIRMWARE and not in the ZIP.
- The core's log lines (the dry run's "refused" for an unported
  opcode) go to port 0xE9 alone, not to the screen.
- Every screen line is at most 79 characters: `say` wraps a longer one
  at a word (`ci_wrap` in `pkg.c`), its continuation lines indented by
  two more. The summary of REPORT.TXT's lines (`ci_screen_summary`)
  wraps there, REPORT.TXT keeps its lines whole.
- The time from the RTC (INT 21h 2Ah and 2Ch), the environment
  "MS-DOS 7.10" or "FreeDOS 7.10" (INT 21h 30h).

`make watcom-check` compiles `report.c`, `biosinfo.c`, `pkg.c` and
`core_os.c` for DOS (`-bt=dos`) and runs `test_cardinfo` built with
Open Watcom.
`tools/dos/nv50info/selftest.sh` runs NV50INFO.EXE under FreeDOS in
QEMU without a card.
