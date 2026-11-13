# Public-release checklist

What the repository needs before it goes public on GitHub, split into
what the documentation restructure of 2026-11-13 fixed and what remains
for the owner. Items for the owner are decisions, code changes or
deletions that documentation work must not make on its own.

## Fixed in the documentation

- **Private paths.** No document names `/home/<user>/...`,
  `~/nvlegacy-traces/...`, `~/win98/...`, `~/Games` or `~/Downloads` as a
  location; evidence kept outside the repository is described as such
  ("capture of 2026-11-09, not in the repository") and the VM directory is
  referred to through `VM_DIR` in `tools/vm/vm.conf` (default `~/win98`).
  The archived hardware log (`docs/history/hw-log.md`) carries the same
  neutral phrasing.
- **Personal data.** The owner is "the owner" throughout the docs; the
  gate log's "passed by" column no longer carries a login name; the design
  document's byline is gone from the repository copy.
- **Session URLs.** None in the tree (checked 2026-11-13).
- **Diary phrasing** removed from the knowledge base; dates remain only as
  evidence.
- **The live design doc** is a snapshot of `docs/DESIGN.md`; the repository
  is the source of truth (`docs/DESIGN.md`, "Where this document lives").
- **Provenance pointers**: `README.md` and `CONTRIBUTING.md` point to the
  `SOURCES.md` files and `drv16/FORKED.md`; nothing in those legal
  statements was reworded.

## For the owner

### Must do before the repository is public

1. **`core/tests/bios/gts250-scripts.txt`** is a 20 KB listing of the
   card's VBIOS init scripts (envytools' `nvbios -p scripts` output on
   NVIDIA's firmware image). Swap it for the synthetic ROM that `test_bios`
   already has (`tools/gen/nvbios_fixture.py` generates the listing;
   `core/tests/test_bios.c` uses it). The ROM image itself was never
   committed (every blob in the history checked 2026-11-13).
2. **`ref/dumps/`** is committed by design (MMIO register dumps under
   nouveau, the mmiotrace of nouveau binding, the VBE mode list, two EDID
   blobs). Decide what a public repository should carry:
   - The register dumps and the trace are readings of the hardware, not
     NVIDIA code; they are the evidence rule 5 rests on. Keep.
   - `2026-11-08-ev2436w-edid.bin` is the owner's monitor's EDID and may
     contain its serial number; `2026-11-08-ms2130-edid.bin` is the capture
     card's. Consider dropping the monitor's EDID or masking the serial.
   - `ref/README.md` still says `dumps/` holds "the VBIOS image"; it never
     did. `ref/` is never modified by documentation work: correct that
     sentence yourself.
   - `ref/dumps/2026-11-08-nouveau-tmds.txt` is cited by the docs,
     `core/disp/README.md` and `core/tests/test_disp.c` but is not
     committed (it exists untracked in the main checkout). Commit it or
     drop the citations.
3. **`LICENSE`** names "the nv50-9x contributors", the project's former
   name; the top-level `Makefile`'s first line says `nv50-9x` too. Decide
   on the name in the licence text (a legal statement, left as it is).
4. **Default user name in scripts**: `tools/vm/host-setup.sh` and
   `tools/linux/mmiotrace-nouveau.sh` default to `${SUDO_USER:-user}`.
   Change the fallback to fail or to `$USER` (code change).
5. **Default private paths in code and code comments**:
   `tools/vm/vmctl.py` (`~/win98/mon.sock`), the `NV50_TEST_ROM` default
   `~/win98/gts250.rom` in `core/tests/test_{bios,clk,disp,native}.c`, the
   `~/win98/debugcon.log` mentions in `tools/win98/*` header comments and
   `drv16/dbgprint.c`, `~/Games` in `tools/vm/make-games.sh` and
   `vm.conf`, `~/nvlegacy-traces/...` in `shader/tests/test_aps.c` and
   `tools/linux/mmiotrace-nouveau.sh`. All are defaults or examples, not
   secrets; acceptable in a public repository, but a `VM_DIR`-based default
   would be cleaner (code change).
6. **`issues/`** is gitignored and stays private; nothing to do.

### Licence headers and third-party code

7. 271 of 364 source files (`.c`, `.h`, `.asm`, `.py`, `.sh` under `core/`,
   `pushbuf/`, `shader/`, `hal32/`, `drv16/`, `vxd/`, `tab32/`, `tools/`)
   carry no licence or copyright line; the repository licence covers them.
   Add an SPDX line (`SPDX-License-Identifier: MIT`) if you want per-file
   clarity (code change, mechanical).
8. Third-party notices present and to keep as they are: `drv16/LICENSE.vmdisp9x`
   and `drv16/FORKED.md` (the vmdisp9x fork), `core/hw/nv50_defs.h` (the
   envytools rnndb contributor list, with e-mail addresses as the upstream
   licence text has them), `hal32/ddi/SOURCES.md`, `drv16/ddi16/SOURCES.md`,
   `vxd/SOURCES.md`, `tools/win98/nvinput/SOURCES.md` (interface facts, no
   DDK text). The generated headers under `core/hw/` carry the rnndb
   licence. Nothing Microsoft-authored is in the tree (checked
   2026-11-13: no file carries a Microsoft or NVIDIA copyright line).
9. `ref/` (gitignored except `dumps/` and `README.md`) is recreated by
   `tools/gen/fetch-refs.sh` from upstream clones at pinned commits; a
   public clone has to run it before `make gen-check`, `shader-hw-check`
   and `ddi-check`. The build itself never needs it (rule 4).

### Content decisions

10. `docs/compat.md` and `tests/games.md` name commercial games and the
    owner's copies of them (disk locations are gone; titles and versions
    stay). Fine for a public repository; check that no CD key or installer
    path survived.
11. The Windows 98 DDK and DirectX DDK are read, never copied; keep it so.
12. `install/BAREMETAL.md` describes the owner's own PC (GA-H55M-UD2H BIOS
    settings). Fine; it is a worked example.
13. Decide whether the live design doc on claude.ai stays (refreshed at
    milestones) or is retired with a pointer to `docs/DESIGN.md`.
