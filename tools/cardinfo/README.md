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
| `pkg.c`, `pkg.h` | a growing text buffer with a small `printf`, CRC-32, SHA-256 and the stored ZIP writer. Portable C |
| `core_os.c` | the `os_*` functions the core files need, for a program that is not the driver (the DOS program, the Watcom test) |
| `regdecode.c` | `check`'s second decoder: a package's registers loaded into the fake card, read by the core |
| `check` | the host side: unpacks a package, checks it, gives the verdict |
| `ref/8800gt/` | the GeForce 8800 GT's REGS.TXT and PCI.TXT, the reference `check` diffs against |
| `tests/test_cardinfo.c` | CRC-32, SHA-256, the ZIP and the report on a synthetic board: the writes of the PROM read and of each switch counted (GCC and Open Watcom) |
| `tests/test_check.py` | the ZIP read back by Python, `check`'s verdicts and its refusals of hostile packages |

## Making a package

Under plain DOS, from the program's folder (the kit's `CARDINFO\`, or
`NV50INFO-<version>.zip` alone, docs/build.md "`make baremetal`"):

    NV50INFO [/DEV bb:dd.f] [/Q] [switches]

On Linux, with the card on vfio-pci:

    flock -w 60 tmp/card.lock build/nv50tool report --out DIR [switches]

Each writes `NV50INFO/` and `NV50INFO.ZIP`, NV50INFO.EXE beside itself,
nv50tool into `DIR`. nv50tool maps BAR0 without write access unless a
writing switch is given, refuses config writes with `/NOPROM` alone and
leaves the bus master bit off. `nv50_core_open` never runs.

## What the package holds

Plain ASCII files with 8.3 names in capitals, in this order in the ZIP:

| File | What |
| --- | --- |
| `REPORT.TXT` | every decoded fact, for people: the PCI IDs and whether the driver's INF has them, the BARs, the PCIe link, the bridge, the primary VGA, BOOT0 and the chip, the state flags, the units in 0x1540 and the context program the core generates for them (words, context size, whether the mask is confirmed), VRAM and its type, the clocks and the performance levels, PTHERM's divider, the sensor, the display engine's state, the VBIOS images and their tables (DCB outputs, connectors with their hotplug lines, I2C ports, GPIO, external devices, the thermal table and the fan), the switches used, a SHA-256 line per other file, the read count |
| `REGS.TXT` | the registers read, one `aaaaaa vvvvvvvv` line each, grouped by `# range` lines. A `# skipped` line says why a range was left out |
| `PCI.TXT` | the card's config space (256 bytes) and its bridge's first 64 bytes |
| `PROM.ROM` | the VBIOS read from PROM, with config 0x50 bit 0 (the ROM shadow) clear: the report clears a set bit for the read (below) |
| `C0000.ROM` | the copy at C0000h, read only on the primary VGA, when the backend reads system memory. It is the VBIOS's runtime image, not the image itself: the 8800 GT's is 52736 of 58880 bytes, 5332 of them changed from 0xb591 on |
| `VBE.TXT` | NV50INFO.EXE's VBE answers: 4F00h, 4F01h for each mode, the mode in use |
| `EDIDn.BIN` | the monitor's EDID on I2C port n, with `/EDID` |

No user or machine name is in it. The images are NVIDIA's firmware:
they stay out of git, so a package with an image is not committed. The
8800 GT's reference in `ref/8800gt/` is its REGS.TXT and PCI.TXT alone.
It was taken after `nv50tool post --force` over a card a driver had
run, so PTHERM and the BAR channel (0x1704) keep the driver's values.

The state flags read "after POST only" when the card is as the PC's
BIOS left it. "a driver has run" names the driver's state that is
there: PGRAPH on in PMC_ENABLE, BAR1 or BAR3 in VM mode, a BAR channel
in 0x1704. A BAR channel alone reads "after POST, but a driver ran
before": neither a POST nor the VM's bus reset clears 0x1704, so in the
VM every report after a Windows session shows it
([docs/hw/basics.md](../../docs/hw/basics.md) "POST and reset
behaviour").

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
| `/NOPROM` | leaves out the PROM read while the ROM shadow is on: the package then has the copy at C0000h alone, and the run is strictly read-only | none |

nv50tool also takes them as `--fuse` or `-fuse`, in any case. `/PROM`
is accepted and changes nothing.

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
2. the unit mask: the context program the core generates for it on the
   fake card loaded with the registers (`regdecode`), its words, its
   context size and non-zero words, and whether the mask is confirmed
   on a card ([docs/hw/ctxprog.md](../../docs/hw/ctxprog.md)
   "Confirmed masks"), or why the core refuses it. A mask that is not
   confirmed adds a note;
3. the images: PROM against C0000h, the version, `bios-trace` and its
   opcode census, `dcb`, `fanctl`, `hpd-state` and `clocks` with
   `--rom`, `test_bios`, `test_clk` and `test_therm` with
   `NV50_TEST_ROM`, the DCB outputs and I2C ports against what
   `core/disp` drives, nouveau's DCB fixups by subsystem ID. With
   C0000.ROM alone the runtime copy's init scripts, performance table
   and `test_bios`/`test_clk` are shown, not judged, and a note asks
   for a package from a run without `/NOPROM`;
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
| `wr32(ctx, off, v)`, `pci_wr32(ctx, off, v)` | `wr32` for the switches, `pci_wr32` also for the PROM read | BAR0 and config writes. Leave both NULL for a `/NOPROM` run: then nothing is written, and with the ROM shadow on PROM is not read |
| `extra_text`, `extra_files`, `n_extra_files` | no | REPORT.TXT's "Backend" section and more files for the package |

The code links with `core/clk.c`, `core/therm.c`,
`core/bios/tables.c` and the context program generator
`core/grctx_nv50.c` and `core/grctx.c`, which need `os_log`,
`os_memset`, `os_lock`, `os_unlock` and `os_sleep_us`. `core_os.c` has them for a program that
is not the driver. `nv50tool`'s backend is `tools/linux/report_vfio.c`.

**The DOS backend** is `tools/dos/nv50info/nv50info.c` (`NV50INFO.EXE`,
Open Watcom and DOS/32A as `tools/dos/lfbtest`):

- It refuses a Windows DOS box: INT 2Fh AX=1600h returns AL other than
  00h or 80h there, and Windows NT's NTVDM has the true DOS version
  5.50. `/WIN` goes on in a Windows 9x DOS box for our tests: the
  environment line says so, and `driver_running` keeps PROM unread and
  config 0x50 unwritten.
- PCI BIOS (INT 1Ah B10Ah, one dword cached) for `pci_rd8`, B10Dh for
  `pci_wr32` (not with `/NOPROM` alone, not under Windows). A scan of
  every function on every bus up to the last one the BIOS or a bridge
  names finds the display-class NVIDIA functions: one package each, or
  the one `/DEV bb:dd.f` names.
- BAR0's 16 MiB mapped with DPMI 0800h for `rd32` and, with a writing
  switch, `wr32` (none when the BIOS left BAR0 without an address or the
  memory decode off), the first MiB of linear memory for `sysmem_rd`.
- The VBE facts (4F00h, 4F01h on every mode, 4F03h) as `extra_text`
  lines and `VBE.TXT`, and `vbe_physbase` when the video BIOS at C0000h
  is the card's (its PCIR ID). Not asked under Windows.
- `file` writes `NV50INFO\` and `NV50INFO.ZIP` beside the program
  (argv[0]'s folder), so a stick or floppy carries the package back,
  the second card's as `NV50INF2`, after a check for 2 MiB free a card.
- The time from the RTC (INT 21h 2Ah and 2Ch), the environment
  "MS-DOS 7.10" or "FreeDOS 7.10" (INT 21h 30h).

`make watcom-check` compiles `report.c`, `pkg.c` and `core_os.c` for
DOS (`-bt=dos`) and runs `test_cardinfo` built with Open Watcom.
`tools/dos/nv50info/selftest.sh` runs NV50INFO.EXE under FreeDOS in
QEMU without a card.
