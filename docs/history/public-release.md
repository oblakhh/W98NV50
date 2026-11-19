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
- **Private matters** (the owner, 2026-11-18): the owner's own PCs'
  problems that are not the driver's, the owner's other devices and
  projects, purchases and personal plans moved on 2026-11-18 into
  `journal.md` at the repository root, which is gitignored
  (CONTRIBUTING.md "Private matters"). Swept: `README.md`,
  `RELEASE-NOTES.md` (the i3's restart hang is no longer a known issue),
  `install/`, `docs/` (not `docs/history/`), and two comments in
  `tools/vm/`; what the driver needs stayed, in neutral words (the test
  PC's BIOS settings, gate evidence, the 3DMark2001 SE comparison). The git
  history was rewritten on 2026-11-18 (item 2): the strings listed there
  are gone from every commit; the moved paragraphs about the test PC's
  own problems stay in older revisions of the docs, in their old words. `docs/history/` (frozen,
  not edited) names the owner's monitor and another machine of the
  owner's with a Radeon X800 Pro used for reference frames; nothing there
  about the test PC's own problems.
- **Session URLs.** None in the tree (checked 2026-11-13).
- **Diary phrasing** removed from the knowledge base; dates remain only as
  evidence.
- **The live design doc** is a snapshot of `docs/DESIGN.md`; the repository
  is the source of truth (`docs/DESIGN.md`, "Where this document lives").
- **Provenance pointers**: `README.md` and `CONTRIBUTING.md` point to the
  `SOURCES.md` files and `drv16/FORKED.md`; nothing in those legal
  statements was reworded.

## The first release, 0.9.0: the user side (2026-11-18)

- **The public name is nv50-legacy** (the owner, 2026-11-18). It is in
  `LICENSE` ("the nv50-legacy contributors"), the titles and text of
  `README.md`, `RELEASE-NOTES.md`, the kit's `README.TXT` and `GUIDE.TXT`,
  the kit's zip (`nv50-legacy-0.9.0.zip`) and `VERSION.TXT`, the About
  box, nvlog's header, `GL_VENDOR`, `GL_RENDERER` and `GL_VERSION`
  (`1.1.0 nv50-legacy 0.9.0`), the INF's provider, manufacturer, disk and
  model strings (the model is "NVIDIA GeForce GTS 250 (nv50-legacy)") and
  the version resources' company and product names. The internal names
  stay `nvlegacy` so that installed drivers and the tools keep working:
  the repository and its folder, file names, the registry key
  `Software\nvlegacy\nv50` and its values, the VxD's device name,
  `C:\NVLEGACY`, script names and code identifiers. The developer
  documents under `docs/` keep "nvlegacy" where they name the repository
  or the folder (build.md "The version").

- **One version source**: `core/include/nv50core/version.h` (0.9.0).
  The VxD's first log line and DDB version, the version resources of
  `nv50.drv` (was 4.0.2.0, "nvlegacy phase 2"), `nv50hal.dll`,
  `nv50gl.dll` and `nv50cpl.dll` (the last three new), the first log
  lines of nv50.drv, the HAL, the ICD and the tab, the tab's About box,
  OpenGL's `GL_VERSION` (`1.1.0 nv50-legacy 0.9.0`, was `1.1.0 dev`),
  nvlog's file header and the kit (`VERSION.TXT`, `nv50-legacy-0.9.0.zip`)
  take it from there; the INF's `DriverVer` (`11/18/2026,0.9.0.0`, was
  0.2.0.0) and the top of the four user documents are checked against
  it in `make test` (`tools/gen/check_version.py`; build.md "The
  version"). api.h and `NV50CORE_API_VERSION` are unchanged.
- **`README.md`** starts with a section for users (what it does, the one
  card, where it was tested, requirements, install, bug reports,
  licence); the developer part follows with the status brought up to
  phase 8.
- **`RELEASE-NOTES.md`**: what is in 0.9.0, requirements (with the BIOS
  hints of BAREMETAL.md), install and removal in short, known limits,
  known issues and the tested games and benchmarks with their results,
  taken from `docs/compat.md`, `docs/open-points.md` and the gate log.
- **The kit** (`make baremetal`): `README.TXT` is now `install/README.md`
  (a short install guide, then the developer notes of `install/`),
  `GUIDE.TXT` is `install/BAREMETAL.md` (was `README.TXT`; its intro, the
  file table, section 10's title and the "tell me" lines aligned with a
  public kit, the rest as revised after the fresh-install test),
  `RELNOTES.TXT` and `LICENSE.TXT` are new.

Decided by the owner on 2026-11-18:

- **Licence**: MIT stays.
- **The public name**: nv50-legacy (above).
- **DirectX 9.0c stays "recommended"**, not required: the VM and the
  fresh-install test ran 9.0c, the i3 PC 9.0a, nothing older was tried.
- **The remote-control tools leave the kit and the repository**: the
  agent `NVAGENT.EXE`, its input VxD `BENCH\NVINPUT.VXD` and their check
  `BENCH\INPTEST.EXE` are no longer in the kit (GUIDE.TXT section 7a
  says a separate tool exists); the agent, the VxD and the host client
  moved with their history into their own repository, nvagent
  (`$NVAGENT_DIR`, default `../nvagent`; tools.md "Remote control");
  `tools/remote/nvremote.py` is a shim that runs its client.
- **The downgrade prompt is accepted**: `NV50.DRV`'s file version goes
  from 4.0.2.0 to 0.9.0.0, so an INF install over an earlier development
  build makes Windows report an older file (RELEASE-NOTES.md says to copy
  it anyway; `INSTALL.BAT` copies without asking). The number matches the
  release.

Still for the owner before the tag (decisions this work did not make):

- **The tag** (`v0.9.0` or as the owner names it) and where the kit's
  zip is published.

To check later in the VM or on the i3 (not run for this change): the
GeForce tab's About box (the first line `nv50-legacy 0.9.0: nv50core.vxd
API ...` fits the box's three lines), Explorer's Properties > Version of
the five driver files, dxdiag's display page (driver version), the first
log lines (`nv50core.vxd 0.9.0`, `nv50.drv 0.9.0`, `nv50hal.dll 0.9.0`,
`nv50gl.dll 0.9.0`, `nv50cpl.dll 0.9.0`), a game's console showing
`GL_VERSION`, the model name "NVIDIA GeForce GTS 250 (nv50-legacy)" in
the driver wizard and the name of the INF's copy in `INF\OTHER`, and an
install of the kit through the INF over the current
build (the downgrade prompt).

## For the owner

### Must do before the repository is public

1. ~~**`core/tests/bios/gts250-scripts.txt`**~~: done 2026-11-18. The
   listing of card A's VBIOS scripts is gone, from the whole history too
   (item 2's rewrite);
   `test_bios` compares its interpreter against nvbios's listing of its
   own synthetic ROM (`core/tests/bios/synthetic-scripts.txt`, `make
   gen-bios`), and against a card ROM's listing made at test time when the
   ROM and nvbios are there. No other file outside `ref/` carries VBIOS
   content (searched 2026-11-18: listings, ROM bytes, script
   disassembly); `ref/dumps/` does, see item 2.
2. **`ref/dumps/`** is committed by design (MMIO register dumps under
   nouveau, the mmiotrace of nouveau binding, the VBE mode list, two EDID
   blobs). Decide what a public repository should carry:
   - ~~**The VBIOS in `2026-11-01-nouveau-bind-warm.trace.xz`**~~: done
     2026-11-18 by the owner's decision, with a rewrite of the whole git
     history (a backup tarball of the repository before it was kept
     outside the repository). The trace had 15232 dword reads of
     0x300000-0x30edfc, the 60928-byte image; they are removed in every
     commit, a comment line marks the place. The same rewrite masked the
     EIZO's serial (below), removed `core/tests/bios/gts250-scripts.txt`
     from every commit, and replaced a few private strings in all
     revisions and commit messages (the owner's user name as a script
     default and in the gate table's "passed by" column, the PSU's model,
     the external keyboard board's model, the sound project's helper's
     name). Every branch was rewritten; 920 commits, the latest tree
     differs only in the trace, the EDID and its test fixture. The
     working branch is `main` since (`p0-hw-bringup` was folded into it).
     **GitHub still has the old history**: `origin` had `main` (the
     first commit) and `p0-hw-bringup` up to 8703e0a, the VBIOS trace
     included. Publishing needs a force push of `main`, deleting the
     remote `p0-hw-bringup`, and, since GitHub may keep unreferenced
     objects, either GitHub support's purge or a new repository.
   - The register dumps and the trace are readings of the hardware, not
     NVIDIA code; they are the evidence rule 5 rests on. Keep.
   - ~~`2026-11-08-ev2436w-edid.bin`'s serial~~: masked in the whole
     history on 2026-11-18 (descriptor 0xFF's serial string `00000000`,
     the checksum byte recomputed, `core/tests/edid_fixtures.h` the
     same; the 32-bit ID serial was 01010101 already). The capture card's
     EDID (`2026-11-08-ms2130-edid.bin`) is a product's, kept.
   - `ref/README.md` still says `dumps/` holds "the VBIOS image"; it never
     did. `ref/` is never modified by documentation work: correct that
     sentence yourself.
   - `ref/dumps/2026-11-08-nouveau-tmds.txt` is cited by the docs,
     `core/disp/README.md` and `core/tests/test_disp.c` but is not
     committed (it exists untracked in the main checkout). Commit it or
     drop the citations.
3. ~~**`LICENSE`'s name**~~: done 2026-11-18 (the owner's decision: MIT
   stays, the public name is nv50-legacy). `LICENSE` names "the
   nv50-legacy contributors" (was "nv50-9x", the project's former name;
   the rest of the text unchanged), and so does the top-level `Makefile`'s
   first line.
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
   `vxd/SOURCES.md` (interface facts, no DDK text; nvinput.vxd's
   `SOURCES.md` went to the nvagent repository with it). The generated headers under `core/hw/` carry the rnndb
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
12. `install/BAREMETAL.md` describes the test PC (GA-H55M-UD2H BIOS
    settings that matter for the driver and for PCI cards). Fine; it is a
    worked example. Its own problems that are not the driver's are in
    `journal.md` (2026-11-18).
13. Decide whether the live design doc on claude.ai stays (refreshed at
    milestones) or is retired with a pointer to `docs/DESIGN.md`.
