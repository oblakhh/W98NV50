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
  referred to through `VM_DIR` in `tools/vm/vm.conf` (default `~/win98`),
  the games directory through `GAMES_SRC`. The archived hardware log
  (`docs/history/hw-log.md`) carries the same neutral phrasing. Checked
  again 2026-11-18: the paths that had come back since (`docs/compat.md`,
  `docs/open-points.md`, four plans) are neutral again.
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

1. ~~**`core/tests/bios/gts250-scripts.txt`**~~: done 2026-11-18. The
   listing of card A's VBIOS scripts is gone (its history stays);
   `test_bios` compares its interpreter against nvbios's listing of its
   own synthetic ROM (`core/tests/bios/synthetic-scripts.txt`, `make
   gen-bios`), and against a card ROM's listing made at test time when the
   ROM and nvbios are there. No other file outside `ref/` carries VBIOS
   content (searched 2026-11-18: listings, ROM bytes, script
   disassembly); `ref/dumps/` does, see item 2.
2. **`ref/dumps/`** is committed by design (MMIO register dumps under
   nouveau, the mmiotrace of nouveau binding, the VBE mode list, two EDID
   blobs). Decide what a public repository should carry:
   - **`2026-11-01-nouveau-bind-warm.trace.xz` contains card A's whole
     VBIOS image**: nouveau reads PROM while binding, and the trace
     records 15232 dword reads of 0x300000-0x30edfc, the 60928-byte image
     (counted 2026-11-18). So NVIDIA's firmware is in the repository and
     its history since commit 74b816f, in this form. Options: strip the
     PROM reads from the trace (`R0 003xxxxx` lines; the PROM shadowing
     is not what the trace is evidence for) and accept that the history
     keeps it, or rewrite the history, or drop the file. Nothing under
     `ref/` was changed.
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
4. ~~**Default user name in scripts**~~: done 2026-11-14, both scripts
   refuse to run without `SUDO_USER`.
5. ~~**Default private paths in code and code comments**~~: done
   2026-11-18. The card-ROM defaults of the core tests come from
   `test_vm_file()` (`core/tests/testcore.h`: `$VM_DIR`, default
   `$HOME/win98` as in `vm.conf`); `vmctl.py`'s socket, `poststate.py`'s
   and `cycle.sh`'s CD image derive from `VM_DIR`; comments say
   `$VM_DIR/debugcon.log` and `$GAMES_SRC`; `test_aps.c` cites its log
   without a path (`mmiotrace-nouveau.sh` already had none). On this host
   every default resolves to the same place as before.
6. **`issues/`** is gitignored and stays private; nothing to do.

### Licence headers and third-party code

7. ~~**SPDX lines**~~: done 2026-11-18. 413 of the 462 `.c`, `.h`,
   `.asm`, `.py` and `.sh` files outside `ref/` and `docs/history/` carry
   `SPDX-License-Identifier: MIT` as their first comment line (after the
   shebang), and `gl/gen/gl_entries.[ch]` get it from their generator.
   Without it, on purpose: the vmdisp9x fork files of `drv16/`
   (`FORKED.md`, their own notices), the verbatim envytools and nouveau
   copies (`shader/backend/nv50/sim/nvhw/`, `tools/gen/ctxprog/nouveau/`)
   and `tools/gen/ctxprog/shim/subdev/fb.h` (an enum copied from
   nouveau), the rnndb-generated headers in `core/hw/` (rnndb licence),
   `core/gr_ctxprog.[ch]` (generated from nouveau, its notice),
   `hal32/ddi/tests/layout.c` and `values.c` (generated and frozen after a
   `ddi-check` review; their generator would have to emit the line), and
   the files that already say "MIT licence" (`hal32/ddi/*.h`,
   `drv16/ddi16/*.h`, `rs2c.py`, `ddi_layout.py`, the ctxprog harness and
   shims). The Win98 binaries built from the tree before and after are
   byte-identical (MinGW with `SOURCE_DATE_EPOCH`; `nv50.drv` differs only
   in its version resource's file date, as between two builds of the same
   source).
8. Third-party notices present and to keep as they are: `drv16/LICENSE.vmdisp9x`
   and `drv16/FORKED.md` (the vmdisp9x fork), `core/hw/nv50_defs.h` (the
   envytools rnndb contributor list, with e-mail addresses as the upstream
   licence text has them), `hal32/ddi/SOURCES.md`, `drv16/ddi16/SOURCES.md`,
   `vxd/SOURCES.md`, `tools/win98/nvinput/SOURCES.md` (interface facts, no
   DDK text). The generated headers under `core/hw/` carry the rnndb
   licence. Nothing Microsoft-authored is in the tree (checked
   2026-11-13: no file carries a Microsoft or NVIDIA copyright line);
   NVIDIA's VBIOS is, inside the nouveau bind trace in `ref/dumps/`
   (item 2).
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
