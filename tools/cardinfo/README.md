# tools/cardinfo: the card-information package

A card-information package tells what W98NV50 needs for a graphics card
we do not have. Its owner runs a program that only reads the card and
sends us the package. Then `check` gives the verdict: supported as is,
needs its PCI ID, needs a context program, needs porting, or out of
scope. The plan is [docs/plans/tesla.md](../../docs/plans/tesla.md)
section 3.

Today `nv50tool report` makes the package over VFIO on Linux. A DOS
program (`NV50INFO.EXE`) builds on the same code.

| File | What |
| --- | --- |
| `report.c`, `report.h` | the report: the register walk, the VBIOS images, REPORT.TXT, REGS.TXT, PCI.TXT and the ZIP, behind a backend. Portable C (rule 2) |
| `pkg.c`, `pkg.h` | a growing text buffer with a small `printf`, CRC-32, SHA-256 and the stored ZIP writer. Portable C |
| `core_os.c` | the `os_*` functions the core files need, for a program that is not the driver (the DOS program, the Watcom test) |
| `regdecode.c` | `check`'s second decoder: a package's registers loaded into the fake card, read by the core |
| `check` | the host side: unpacks a package, checks it, gives the verdict |
| `ref/8800gt/` | the GeForce 8800 GT's REGS.TXT and PCI.TXT, the reference `check` diffs against |
| `tests/test_cardinfo.c` | CRC-32, SHA-256, the ZIP and the report on a synthetic board, without writes (GCC and Open Watcom) |
| `tests/test_check.py` | the ZIP read back by Python, `check`'s verdicts and its refusals of hostile packages |

## Making a package

    flock -w 60 tmp/card.lock build/nv50tool report --out DIR [switches]

This writes `DIR/NV50INFO/` and `DIR/NV50INFO.ZIP`. The card is opened
for reading only: BAR0 is mapped without write access, config writes
are refused and the bus master bit stays off. `nv50_core_open` never
runs.

## What the package holds

Plain ASCII files with 8.3 names in capitals, in this order in the ZIP:

| File | What |
| --- | --- |
| `REPORT.TXT` | every decoded fact, for people: the PCI IDs and whether the driver's INF has them, the BARs, the PCIe link, the bridge, the primary VGA, BOOT0 and the chip, the state flags, the units in 0x1540 and the context program that matches them, VRAM and its type, the clocks and the performance levels, PTHERM's divider, the sensor, the display engine's state, the VBIOS images and their tables (DCB outputs, connectors with their hotplug lines, I2C ports, GPIO, external devices, the thermal table and the fan), the switches used, a SHA-256 line per other file, the read count |
| `REGS.TXT` | the registers read, one `aaaaaa vvvvvvvv` line each, grouped by `# range` lines. A `# skipped` line says why a range was left out |
| `PCI.TXT` | the card's config space (256 bytes) and its bridge's first 64 bytes |
| `PROM.ROM` | the VBIOS read from PROM, while config 0x50 bit 0 (the ROM shadow) is clear |
| `C0000.ROM` | the copy at C0000h, read only on the primary VGA, when the backend reads system memory |
| `EDIDn.BIN` | the monitor's EDID on I2C port n, with `/EDID` |

No user or machine name is in it. The images are NVIDIA's firmware:
they stay out of git, so a package with an image is not committed. The
8800 GT's reference in `ref/8800gt/` is its REGS.TXT and PCI.TXT alone.
It was taken after `nv50tool post --force` over a card a driver had
run, so PTHERM and the BAR channel (0x1704) keep the driver's values.

The state flags read "after POST only" when the card is as the PC's
BIOS left it. "a driver has run" names what shows it: PGRAPH on in
PMC_ENABLE, BAR1 or BAR3 in VM mode, a BAR channel in 0x1704.

**The format** is version 1. The first line of REPORT.TXT is
`NV50INFO report, format 1`, the first line of REGS.TXT and PCI.TXT
`# NV50INFO REGS format 1` and `# NV50INFO PCI format 1`. A change that
an older `check` would misread raises `CI_FORMAT` in `report.h`.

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

Without a switch the report only reads. Each switch adds writes, and
REPORT.TXT lists the switches used.

| Switch | What it does | Writes |
| --- | --- | --- |
| `/FUSE` | reads the fuses (0x21000), for the sensor's calibration bit 0x1a8 | sets 0x1084 bit 11 around the reads, then the old value |
| `/BARSIZE` | sizes the BARs and the ROM BAR by writing ones. The Linux backend knows the sizes without it | config 0x04, the BARs and 0x30, each put back |
| `/DACSENSE` | load detection on each DAC of the DCB, as nouveau's `nv50_dac_sense` | the DAC's power and load registers, put back |
| `/I2C` | probes the thermal chips' addresses on each bit-banged I2C port | the port registers |
| `/EDID` | reads 128 bytes (and one extension) at 0x50 on each port | the port registers |
| `/DEEP` | all of the above | |

nv50tool also takes them as `--fuse` or `-fuse`, in any case.

## How check is used

    tools/cardinfo/check [--tools DIR] [--build DIR] [--work DIR] PACKAGE

PACKAGE is an `NV50INFO.ZIP`, an `NV50INFO` folder or the folder that
holds one. `check` treats it as untrusted. It unpacks it with Python's
`zipfile` into a new folder under `tmp/cardinfo/` and refuses a package
with an absolute path, `..`, a name that is not `NV50INFO/` and an 8.3
name, a link, an entry above 1 MiB, more than 64 entries, a missing
REPORT.TXT, REGS.TXT or PCI.TXT, or a file whose SHA-256 is not the one
in REPORT.TXT. Nothing from the package is executed. The images are
parsed only by our tools, built with `-fsanitize=address,undefined`
into `build/cardinfo/asan` (`--tools DIR` takes the tools in DIR as
they are).

Then one line per step, its details below it:

1. the checksums, the tool, the switches, the state, the chip from
   BOOT0, the PCI ID against the INF and pci.ids;
2. the unit mask against the committed context programs. Without a
   match nouveau's generator runs for that mask and writes the
   program's words and summary into `build/cardinfo/ctxprog-check/`;
3. the images: PROM against C0000h, the version, `bios-trace` and its
   opcode census, `dcb`, `fanctl`, `hpd-state` and `clocks` with
   `--rom`, `test_bios`, `test_clk` and `test_therm` with
   `NV50_TEST_ROM`, the DCB outputs and I2C ports against what
   `core/disp` drives, nouveau's DCB fixups by subsystem ID;
4. the registers decoded by the core on the fake card (`regdecode`):
   the card gate, VRAM, the crystal and the clocks, beside the report's
   own lines for the RAM, the partitions, PTHERM's divider, the sensor
   and the VBE address, and a diff against the nearest reference in
   `ref/` (REGS.DIFF in the work folder);
5. the verdict.

The last line is the verdict, for example `verdict: supported as is`.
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
| `file(ctx, name, data, len)` | yes | writes `NV50INFO/<NAME>` and at the end `NV50INFO.ZIP`. A nonzero return sets `sink_error` |
| `tool`, `environment`, `time` | yes | the program and version, the OS and how the card is reached, the local date and time (also the ZIP's) |
| `bus`, `dev`, `fn` | yes | the card's address |
| `sysmem_rd(ctx, phys, buf, len)` | no | physical memory, for C0000h. Without it there is no C0000.ROM |
| `bar_size(ctx, index, &size)` | no | a BAR's size when the OS knows it (index 6 is the ROM BAR). Without it only `/BARSIZE` sizes them |
| `primary_known`, `primary_vga` | no | whether the card is the primary VGA, when the OS knows. Otherwise the bridge's VGA forwarding decides |
| `vbe_physbase` | no | the VBE linear framebuffer's address (4F01h's PhysBasePtr), 0 when unknown. The report compares it with BAR3 + 16 MiB |
| `sleep_us(ctx, us)` | for `/DACSENSE`, `/I2C`, `/EDID` | a delay |
| `wr32(ctx, off, v)`, `pci_wr32(ctx, off, v)` | for the switches | BAR0 and config writes. Leave them NULL for a backend that only reads: every switch then writes nothing |
| `extra_text`, `extra_files`, `n_extra_files` | no | REPORT.TXT's "Backend" section and more files for the package |

The code links with `core/clk.c`, `core/therm.c` and
`core/bios/tables.c`, which need `os_log`, `os_memset`, `os_lock`,
`os_unlock` and `os_sleep_us`. `core_os.c` has them for a program that
is not the driver. `nv50tool`'s backend is `tools/linux/report_vfio.c`.

**What the DOS program adds** (`NV50INFO.EXE`, Open Watcom and DOS/32A
as `tools/dos/lfbtest`):

- It refuses to run in a Windows DOS box: INT 2Fh AX=1600h returns AL
  other than 00h or 80h there. The report needs the card as the BIOS
  left it, with no driver on it.
- PCI BIOS (INT 1Ah B1xxh) for `pci_rd8` and `pci_wr32`, a search for
  the first display-class NVIDIA function for `bus`, `dev`, `fn`.
- BAR0 mapped with DPMI 0800h for `rd32` and `wr32`, the first 1 MiB
  of linear memory for `sysmem_rd`.
- The VBE facts: 4F00h's version, OEM string and total memory, 4F01h's
  PhysBasePtr of a linear mode for `vbe_physbase`, as lines in
  `extra_text`.
- `file` writes `NV50INFO\` and `NV50INFO.ZIP` beside the program
  (argv[0]'s folder), so a stick or floppy carries the package back.
- The time from the RTC (INT 21h 2Ah and 2Ch), the environment
  "DOS x.y" (INT 21h 30h).

`make watcom-check` compiles `report.c`, `pkg.c` and `core_os.c` for
DOS (`-bt=dos`) and runs `test_cardinfo` built with Open Watcom.
