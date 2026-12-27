# The shadow framebuffer: ordinary memory under a DOS program's VBE framebuffer

Written 2026-11-19. Steps S0 to S3 are done in the VM, and the text has
their findings. The bookkeeping is `core/shadowfb.c`, the Windows side
`vxd/shadow.c` (`vxd/design.md` section 11). On the test PC only Duke
Nukem 3D has run with it (step S5). It is roadmap item 3 (`docs/roadmap.md`) and takes up the columns written into the VBE framebuffer, parked in
`docs/history/plans/minivdd-plan.md` section 5d. The facts it rests on are in
`docs/hw/display.md` "Release and DOS boxes", `docs/ddi/runtime.md`
section 13 and `docs/software.md` "Duke Nukem 3D in a full-screen DOS box"; what this file adds is
the design, what is not verified, the steps and their gates.

Words used here: the **window** is the VBE modes' linear framebuffer,
BAR3's upper 16 MiB, an alias of VRAM [0, 16 MiB) (`core/bar.c`,
`NV50_BAR3_VBE_OFFSET`; PhysBasePtr `f7000000` on the test PC). The
**program's PTEs** are the 4096 page-table entries of the VxD's
`_MapPhysToLinear` mapping of the window, which are also the DOS
program's (section 3.1). A page of the window is **direct** when its PTE
points at the card and **shadowed** when it points at a locked page of
ordinary memory. The **card view** is the mapping the driver itself
writes the card through (section 3.3).

## 1. The problem

- A DOS program in a VBE mode with the linear framebuffer bit draws
  through the window. With write-combining on it (`LfbWC`: PAT on the
  test PC, `core/os/win9x_vxd.c` `lfb_write_combine`) a row costs 1 ns a
  byte and a column 96 ns a byte: an 800x600 page in rows 500 us, in
  columns 46 ms (the test PC, `VBEPACE 10 vm`, 2026-11-19,
  `docs/hw/display.md` "The VBE framebuffer's caching"). Every byte of a column goes to
  another cache line, and a write-combining buffer evicted after one
  byte costs what an uncached write costs (`docs/hw/display.md`,
  "The VBE framebuffer's caching").
- Duke Nukem 3D's engine draws walls and sprites in columns. On the test
  PC 82 % of its display starts come one frame after the one before and
  14 % two frames (65 % and 28 % uncached; the trap's log, 2026-11-19,
  `docs/hw/display.md` "The VBE framebuffer's caching").
- Reads are slower still, and write-combining does not help them. Duke
  Nukem 3D's frame rate drops in front of a mirror (the owner, 2026-12-26).
  Its engine draws a small mirror by reading the picture back from the
  card (`docs/software.md` "Duke Nukem 3D in a full-screen DOS box").
  `VBEPACE`'s phase `r` measures such a copy.
- The write-combining gain is used up. What is left is to take the
  program's writes and reads off the bus altogether.

## 2. The idea, and the requirement

While a DOS VM is on the display in a VBE mode with a linear
framebuffer, the pages of the window it uses are shadowed: its writes
and reads go to ordinary write-back memory. The driver copies to the
card, in rows through a write-combining view,

- at each trapped page flip, what is dirty in the page that becomes
  visible, before the display start is committed (section 6);
- at each tick, about once a frame, what is dirty in the visible page, for
  programs that draw into the page on show (section 5);
- everything dirty, and the PTEs back to the card, before anything else
  reads or writes the card's memory: a mode set, a BIOS call that draws,
  the VDD's save for a switch to the background, the end of the VM
  (sections 7 and 8).

The owner's requirement: **existing games must not notice.** The design
answers it with three properties:

1. Every page of the window is at every moment either direct or
   shadowed, and either is correct for the program; a page the driver
   cannot shadow stays direct and merely slow.
2. Whenever anything but the program touches the card's memory, the
   shadow is first written out and taken away ("sync-down", section
   3.5); pages come back into the shadow only by the program's own
   accesses.
3. Any surprise (a PTE that is not what it should be, a second mapping,
   a bank call, an allocation that fails) ends in sync-down, a loud log
   line and the direct mapping of today (section 11).

It is off by default until section 13's tests have run (`ShadowLfb`,
section 10).

## 3. The mechanism

### 3.1 Where the program's PTEs live

- **Fact** (`docs/ddi/runtime.md` section 13, "A physical range is
  mapped once", VM, 2026-11-19): a DOS program's DPMI 0800h mapping of
  the window uses the page-table entries of the VxD's own
  `_MapPhysToLinear` of BAR3; PAT bits set on the VxD's mapping changed
  the speed of the DOS program's writes (`VBEPACE` phase `m`: rows 20.3
  ms to 0.38 ms). The same on the test PC (rows 500 us with `LfbWC`).
- **Fact**: the mapping's linear address lies in the shared system arena
  (BAR3 at `e6600000` in the VM, `docs/ddi/runtime.md` section 13), and
  the PAT code reaches its page tables through the page directory of the
  CR3 it reads when the VxD loads, in the system VM's context
  (`core/os/win9x_vxd.c` `bar_pat_write_combine`); the change is seen in
  the DOS VM. So the page tables of this range are the same in both
  contexts.
- **Fact** (`docs/ddi/runtime.md` section 13, VM): every VM runs on one
  page directory. CR3 and the window's PDEs in the DOS VM are those of
  the load, and all 4096 PTEs still map the window after the program's
  own mapping.
- **Fact** (the same place): `_MapPhysToLinear` of a range inside the
  VxD's mapping returns the address in it from a list of its own. It
  neither reads nor writes a PTE, so a swapped entry stays as it is and
  does not hide the mapping.
- The 4096 PTEs are 4 KB entries: the PAT code refuses a 4 MB PDE and
  checks each PTE's frame before it touches it; the shadow code does the
  same.

Consequence: there is one set of PTEs, not one per VM. A shadowed page
is shadowed for every context. That is wanted for the program (its
protected-mode code, its interrupt handlers and the protected-mode
interface's code all see the same memory) and it is why the driver
needs a card view of its own (3.3).

### 3.2 Which VMM services, and which not

Names and numbers as in `ref/vmdisp9x/vmm.h` (reference only) and RBIL
table 01265; **the semantics below are from the DDK's documentation as
remembered, not from a document in the repository, and none of these
services is used by the driver today except where noted**. Each is
confirmed before a step depends on it (S0 did so where the table says it).

| Service | Number | Use here |
| --- | --- | --- |
| `_MapPhysToLinear` | 006Ch | used today: BARs, the page directory and the page tables (`core/os/win9x_vxd.c`). The shadow reaches the program's PTEs the same way |
| `_PageAllocate` (`PG_SYS`, `PAGEFIXED`) | 0053h | used today (the log ring, `os_pinned_alloc`). The shadow's pool, in pieces of 64 pages; fixed pages are locked, no `_LinPageLock` (0063h) is needed |
| `_CopyPageTable` | 0061h | the physical addresses of the pool's pages. Works (S2) |
| `_PageFree` | 0055h | the pool, at disarm |
| `Hook_V86_Int_Chain` | 0041h | INT 10h of the DOS VM before the VBIOS runs (section 8). It sees DPMI 0300h and an INT 10h in protected mode too (S0) |
| `Hook_Device_Service` | 0090h | a hook on `_MapPhysToLinear` itself, to see a second mapping of the window (section 8). Unverified: hooking a C-convention VMM service |
| `Schedule_VM_Event` | 000Fh | not needed: the pool is allocated whole at arming (3.4). Works (S0) |
| `Set_Global_Time_Out`, `Cancel_Time_Out` | 003Ch, 003Eh | used today (`vxd/main.c`, `vxd/minivdd.c`): the tick (section 5) |
| `Get_VM_Exec_Time`, `Enable_Local_Trapping` | 0040h, 0098h | used today (`vxd/minivdd.c`), unchanged |

Not usable for the swap itself, as far as the documentation goes
(unverified, stated so the question is not asked again):

- `_ModifyPageBits` (0060h) changes attribute bits of pages in a VM's
  V86 address space, not of a system-arena mapping, and does not change
  a frame.
- `_PageModifyPermissions` (0133h) changes the permissions of pages
  from `_PageReserve`/`_PageCommit`; a `_MapPhysToLinear` range is not
  such a range, and permissions are not the frame or the dirty bit.
- `_PhysIntoV86` (005Eh), `_MapIntoV86`, `_LinMapIntoV86`,
  `_Assign_Device_V86_Pages` work on the first megabyte of a VM: the
  VDD's business with A0000h, not touched here (section 9).
- `_PageCommitPhys` (0128h) maps physical pages into a range from
  `_PageReserve` (011Dh): not for the program's PTEs, but the fallback
  for the card view (3.3).

So **the swap is a direct store into the PTE**, as `LfbWC`'s PAT bit is
today: no documented service points an entry of a `_MapPhysToLinear`
mapping at another frame. Per page:

- shadow: check that the PTE is present and maps window + offset (as
  `bar_pat_write_combine` does); save it; store `frame of the pool page
  | (old & (P | RW | US)) `, with PCD, PWT, bit 7 (PAT), A and D clear;
  `INVLPG`.
- unshadow: check that the PTE still holds the pool page's frame; store
  the saved entry (with whatever cache bits `LfbWC` left) with A and D
  clear; `INVLPG`.

A check that fails changes nothing more and goes to section 11.

### 3.3 The card view

With the program's PTEs pointing at ordinary memory the driver needs
another way to the card's memory.

- **First choice: BAR1.** VRAM [0, 32 MiB) is identity-mapped in BAR1
  (`NV50_BAR1_IDENT_DEFAULT`, `core/include/nv50core/core.h`), BAR1 is
  write-combining already (MTRR.VXD on the test PC, PAT in the VM:
  `docs/hw/display.md`), and BAR1 + x equals BAR3 + 16 MiB + x after
  init (card B, `nv50tool vbe-fb`, 2026-11-15, `docs/hw/display.md`
  "Framebuffer address"). It
  holds in a full-screen DOS box too, both ways, from the first page to
  the last (S0, the same section).
- **Fallback**: a second mapping of the window's physical range with its
  own PTEs (`_PageReserve` + `_PageCommitPhys`; a second
  `_MapPhysToLinear` hands out the same PTEs) and the PAT bit on those.

The copy is `rep movsd` over whole 4 KB pages in ascending addresses
(every write-combining buffer fills), and ends with a store that drains
the buffers (`sfence` where CPUID has SSE, a locked instruction
otherwise) before anything depends on the card having the bytes: the
commit of a start, a BIOS call.

Rule 6 (never touch VRAM the VBIOS owns: the first 256 KB and the last
1 MB): the window is VRAM from 0, and the VBIOS's VBE modes scan out
from 0. The copy writes there only what the DOS program wrote, to the
addresses it wrote, in a mode the VBIOS set for it, and nothing above
VRAM 16 MiB. The last 1 MB is out of reach. The owner has agreed to this
exception from the rule, for this copy only (2026-12-26). The one other
write is the zeroing of section 3.4. It is not part of that exception and
needs none: it leaves out the first 256 KB and never comes near the last
1 MB. It does reach pages the program has not touched, so it runs only
with `ShadowLfb` 1 and only up to the pool's limit.

### 3.4 Pages come into the shadow by use

The driver does not know how much of the window a program uses (Duke
Nukem 3D: seven pages of 480000 bytes; the VBIOS reports 14336 KB). So:

- At arming every page is direct and its accessed bit is cleared.
- **After a mode set that clears the memory** the pages are taken at
  once and without reading: "Taking pages by zeroing them" below.
- At every sync point (a tick, a flip) the driver looks at the
  accessed bits of the direct pages. A page the program has touched is
  taken into the shadow: the write-combining buffers drained (the card
  view does not see what waits in them), the page read from the card
  view into a pool page, then the PTE swapped. At most
  1.5 ms a tick, the rest at the next. **Reading
  is slow**: 0.68 ms a page in the VM (S0), about 1.2 ms on the test PC
  by phase `r`'s four-byte reads. A tick under 2 ms takes 2 pages in the
  VM and 1 on the test PC, and Duke Nukem 3D's 821 pages would take
  7 to 14 s. So this is the way for the pages that cannot be zeroed:
  after a mode set with bit 15, a BIOS call that draws, a return from
  the background.
- The pool is allocated whole at arming, in pieces of 64 pages (256 KB),
  inside function 47: the zeroing below has no later moment. The
  time-out's callback could not do it (asynchronous services only).
- A page that cannot be taken (the pool at its limit, an allocation
  that fails) stays direct: correct, slow, one log line.

Until its page is taken a program's accesses go to the card as today.

**Taking pages by zeroing them.** A 4F02h without bit 15 asks for
cleared memory, so zero is the right content of every page after it.
**The VBIOS does not clear every page**: the times say that it clears
about the picture and leaves the rest of the window as it was
(`docs/hw/display.md` "Mode sets", inferred, not read back). A pool page
of zeros over such a page would differ from the card. So the driver
assumes nothing: it writes zeros to the pool page **and to the card**,
and both agree whatever the VBIOS did. That costs a copy a page instead
of a read, 1.4 us in the VM. The rule (`nv50_shadow_take_zero`), all of
it needed:

1. The 4F02h was seen before the VBIOS ran (the INT 10h hook) with bit
   15 of BX clear, and it answered 004Fh. The bit of the program's
   request decides, not the mode number the VBIOS keeps.
2. It is the first function 47 after that call. Function 47 comes twice
   for one 4F02h (S0's logs), and the program may have drawn in
   between. The second one changes nothing.
3. Nothing has run since: the pool is allocated and the pages are taken
   inside that function 47. A tick, a flip, a BIOS call or a switch ends
   the chance.
4. The page's accessed bit, cleared at arming, is still clear. This
   catches a program that ran after all.
5. The page is not in the VBIOS's 256 KB (rule 6). Those 64 pages are
   read, 45 to 80 ms once a mode set, or come by use.

What the VBIOS wrote after its clear, outside the 256 KB, is zeroed
with the rest. VBE promises the program cleared memory there, and no
such write is known. What else is lost is what the desktop left in
[1 MB, 16 MB): its picture, which is drawn again at the return, and
flip chains of a DirectDraw program in the background. A DOS program
may overwrite these today, but one that uses few pages does not. S2
checks that such a program comes back right.

### 3.5 States, and the two ways down

Per VM (one at a time, the VM of `mv_flip_vm` in `vxd/minivdd.c`):

- **off**: nothing. Every page direct.
- **armed**: the program is in a VBE mode with the linear framebuffer
  bit, on the display; pages are taken as they are used.
- **held off**: armed once, then something forbade it (section 11);
  stays so until the VM's next mode set.
- **dead**: off until the restart (section 11).

Between functions 39 and 40 the shadow is **paused** as well: all pages
direct, none taken.

Two operations take pages out, both for the whole window at once:

- **sync-down**: every dirty shadowed page copied to the card, then
  every shadowed page's PTE restored. Afterwards the card holds exactly
  what the program wrote and the program sees the card. Used before
  anything else touches the card's memory.
- **discard**: PTEs restored without a copy. Used only where the card's
  content is the newer one (after the VDD's restore, section 7).

An entry that no longer holds its pool page is left alone in both: the
page counts as lost, the state is dead and the pool is never freed.

Neither frees the pool; the pool is freed at disarm, from a context
that may call `_PageFree`, and **never while any PTE holds one of its
frames**: they are counted, all 4096 entries are looked at, and the
free does not happen when one is found.

### 3.6 TLB

- Every PTE store is followed by `INVLPG` of that linear address, as in
  the PAT code. `INVLPG` also removes a global entry, which a CR3 reload
  would not; Windows 98 does not set CR4.PGE (S0, VM).
- A cleared dirty or accessed bit needs the `INVLPG` too: the CPU sets
  the bit in the PTE only when the TLB entry does not have it yet.
- Windows 98 runs one processor: no other CPU holds a stale entry.
- Other VM contexts: the TLB is the CPU's, not a context's; the entry
  is gone for all. Stores happen in ring 0 while no VM runs.
- Cost: one `INVLPG` and one later page walk per changed page; 118
  pages for a fully dirty 800x600x8 page a frame, 68 ns each in the VM
  (S0): 8 us.

## 4. Reading back from video memory

A program's read goes to the same PTE as its write: it reads the shadow,
which holds what it wrote, at memory speed (reads from the card are not
helped by write-combining: `docs/history/plans/minivdd-plan.md` section 6).

What the shadow must hold that the program did not write:

- **What was in the card's memory before the page was taken**: read
  from the card when the page is taken (3.4).
- **What the VBIOS draws** (text output, a mode set's clear): the shadow
  is taken away before the VBIOS runs and comes back by use, read from
  the card again (section 8).
- **What the VDD restores** after a switch from the background: the same
  (section 7).
- Nothing else writes VRAM [0, 16 MiB) while a DOS box is full screen:
  the engine is released, no interrupt of the card arrives, the cursor
  channels are down (`docs/hw/display.md` "The driver does not hold a
  DOS program up").

A straddling page (480000 is not a multiple of 4096: a 4 KB page can
belong to two of the program's pages) is one unit: taken, copied and
cleaned whole, so both halves are right whichever page caused it.

## 5. Programs that do not flip

A program that draws into the page on show sees its pixels on the
screen only when the driver copies them.

- **What is copied**: the visible range is the display start (the last
  one committed; the engine's mirror 0x61940c / 0x619434 when none was
  trapped yet) plus pitch x height of the mode. Its shadowed pages with
  the dirty bit set are copied in ascending order; for each, the bit is
  cleared and the entry invalidated **before** the copy. The pitch is in CR13 and CR3B. The height is CR12's with its two
  bits in CR07, or the picture's height in head 0's raster when that is
  more. (On a digital screen the VBIOS scales 800x600 into a 480-line
  raster, so the raster alone is not enough.) When a value is
  implausible, the range is the whole window: more copying, never less
  than needed.
- **When**: at a tick, about once a frame, **anywhere in the frame**:
  the time-out cannot be placed in the blank (below). A copy that the
  beam overtakes tears, as unsynchronised drawing does today. Lag: what
  the program draws during one frame is on the screen in the next. No
  rule of the bookkeeping depends on where or how late a tick comes.
- **The clock.** No interrupt of the card arrives while the display is
  released, and the engine is the VBIOS's: the vertical-blank interrupt
  is not switched on (it would be hardware code in the VBIOS's state,
  with no nouveau dump to diff against: rule 5). A trap of port 3DAh is
  ruled out by measurement (82000 reads a second, the sound 200 ms
  late: `docs/hw/display.md` "A longer retrace bit"). The clock is a
  global time-out, armed again at each tick. Steering it by head 0's
  line counter buys nothing at the grain below.
- **The clock's grain**: how finely a global time-out can be placed in a
  full-screen DOS box. Known: time-outs are punctual during play (the
  500 ms tick is served 0.13 to 0.2 ms late on average; the driver's 10
  ms poll runs, `docs/hw/display.md`). **Measured in S0** (VM): the
  grain is the interrupts that arrive. In a program that touches no port
  a 1 ms time-out is 2 to 5 ms late, and with the PIT at 120 Hz, as
  Build-engine games have it, up to 7.6 ms: one chance a timer tick.
  The blank is 1.4 ms, so **the tick cannot be placed in it** this way.
  The copy stays correct and tears like unsynchronised drawing. A
  program that flips is not concerned: its copy runs at the flip.
- **`DosRetrace`** is unchanged and still wanted: it lengthens the
  card's own retrace bit (CR11), which the program polls itself. A
  program that waits for the bit and then draws has its drawing copied
  at the next tick.
- The tick runs for every armed VM, flipping or not: a flipping game
  may also draw into the page on show. With nothing dirty it reads the
  visible range's PTEs and returns.
- The tick also does section 3.4's taking and section 11's checks.
- A trapped CRTC access and the tick can meet (whether a time-out's
  callback can interrupt the driver's trap handler is not established):
  one busy flag; the tick that finds it set does nothing and arms the
  next.

## 6. Programs that flip

The flip is already in the driver's hands: every write of the display
start by a VM in a VBE mode comes through `nv50vxd_crtc_out`
(`vxd/minivdd.c`), whether the program calls INT 10h 4F07h or the
protected-mode interface (Duke Nukem 3D: eight CRTC writes a flip, no
INT 10h, `docs/software.md`).

The order at the write of CR35 (`flip_commit`):

1. The new start is known (the held CR0C/CR0D and the CR35 being
   written). The range it makes visible is start + pitch x height.
2. Interrupts on: that range's dirty shadowed pages are cleaned and
   copied to the card as in section 5 (the whole page at worst: about
   0.5 ms for 800x600x8 on the test PC, to be measured with `rep
   movsd`), the write-combining buffers drained.
3. Then `flip_commit` as it is today: interrupts off, the look at the
   line counter, the two stores into the mirror, read back.

The copy comes first because a start committed before its page is on
the card shows a frame of old content. The page being left needs
nothing: it is shown until the display takes the new start, and the
program's next drawing goes to the shadow of another page.

- **Relative to the retrace.** The display takes the start at one line
  of the raster (`docs/hw/display.md` "Display start"). A flip whose
  copy runs across that line is shown a frame later than it would be
  without the copy: for a program whose flips are spread over the
  raster (Duke Nukem 3D's are, `docs/software.md` "What it does") that
  is copy time / frame time of its flips, about 3 % with 0.5 ms. A
  program that waits for the retrace bit first writes after the take
  line anyway and has the rest of the frame. The log's existing split
  (starts one frame, two frames after the one before) is the measure.
- **The other paths that write a start** do the same copy first: the
  time-out that writes held low bytes late (`nv50vxd_flip_flush`: its
  callback is asynchronous, and the copy touches memory only), and the
  low bytes of a program that writes CR0C/CR0D alone (`mv_lowonly`). A
  smooth scroll by such a program copies only what is dirty in the new
  range.
- **The 30 ms rule** (`FLIP_HOLD_RUN_MS`, by `Get_VM_Exec_Time`) is
  unchanged: the copy happens at the commit, not while bytes are held,
  and its half millisecond is far below the rule's 30 ms whether or not
  the VM's clock counts it.
- **A flip to a page whose pages are direct** copies nothing.
- A page shown again without having been drawn into has no dirty bit:
  nothing is copied.

`ShadowLfb` needs `DosFlip` (and `MiniVDD`): without the trap the
driver does not see the flip, and a start that changes behind its back
would show stale memory until the next tick. With `DosFlip` 0 the
shadow is off.

## 7. Leaving: mode sets, the background, the desktop, the end of the VM

In each case the rule is section 2's second property: sync-down before
anything else touches the card's memory.

| Event | Where the driver learns of it | What it does |
| --- | --- | --- |
| The program sets another mode (INT 10h AH=00h) | PRE_INT_10_MODE_SET (48), before the VBIOS (today's `flip_disarm`) | sync-down, disarm |
| The program sets a mode through 4F02h | the INT 10h hook (section 8), before the VBIOS; VESA_CALL_POST_PROCESSING (47) after it | before: sync-down (with bit 15 the kept memory must be the program's). After: arm again if it is an LFB mode, else disarm |
| Alt+Tab, Alt+Enter, any switch to the background | PRE_HIRES_SAVE_RESTORE (39), before the first bank call (S0) | sync-down before the VDD's save, and no taking of pages until 40 |
| The VDD's restore when the program comes back | POST_HIRES_SAVE_RESTORE (40), POST_HIRES_TO_VGA (5) | discard (nothing should be shadowed; a count above 0 is logged), accessed bits cleared, armed |
| The desktop comes back | PRE_VGA_TO_HIRES (6) | sync-down if anything is still shadowed, with a warning: it should have happened before |
| The VM ends, or dies | `vxd_minivdd_vm_gone` (VM_Not_Executeable), today's path | sync-down while the VM still owns the CRTC, else discard; disarm; the pool freed |
| Windows goes down, a fault's blue screen | System_Exit, the driver's fault path | discard; the pool is not freed (nothing may point at freed memory, and nothing is lost by keeping it) |
| The VM loses the CRTC without any of the above | the tick: `VDD_Get_VM_Info` | sync-down, error line |

**The switch to the background is the case that decides.** The VDD
stops the VM at once and saves its video memory through the VBIOS's
bank calls, that is from the card, then calls POST_HIRES_SAVE_RESTORE
(`docs/ddi/runtime.md` section 13). Hidden pages the program has drawn
and not yet shown are in the shadow only; the save must find them on
the card. **PRE_HIRES_SAVE_RESTORE (39) is that call** (S0,
`docs/ddi/runtime.md` section 13): it comes after the VM has stopped and
1.6 ms before the first bank is read, with Alt+Tab, Alt+Enter and
Ctrl+Esc alike, and what the driver writes to the card in it is in the
save. CHECK_SCREEN_SWITCH_OK (43) comes earlier still. The VDD issues a
4F05h, 4F01h and 4F07h of its own between 43 and 39, and they pass the
INT 10h chain: the hook must not take that 4F05h for the program's
(8.2), or every switch holds the VM off. So S2 pauses at 43, and finds
out what ends the pause when the switch is refused.
`Set_Device_Focus` and `VM_Suspend` come too late or not at all. The save
takes about 27 s in the VM and the driver's time-outs run during it, so
the tick must take no page between 39 and 40.

The program can also go on right after 40, with neither PRE_VGA_TO_HIRES
nor a restore (seen once, after Ctrl+Esc): 40 has to arm again.

On the way back the VDD sets the mode again with bit 15, restores the
memory through the bank calls and calls POST_HIRES_SAVE_RESTORE: all of
it lands on the card while every page is direct, and the program's
first accesses take the pages into the shadow again, read from the
restored card. S2 reads the pages the program had used before the save in
one go, inside function 40: 821 pages in 0.44 s in the VM.

The driver's own release and re-take of the display (PRE_HIRES_TO_VGA,
`RestoreDesktopMode`) are not changed. The window's PTEs are all direct
whenever the desktop is up.

## 8. Edge cases

### 8.1 The VBIOS writes video memory itself

In a VBE mode the VBIOS draws for INT 10h text output (AH=09h, 0Ah,
0Eh, 13h), scrolls (06h, 07h), pixels (0Ch) and clears at mode sets. It
runs in the VM (V86 mode) and reaches the card through the A0000h
window or its own means, not through the program's PTEs: it would draw
under the shadow and read old content.

- **The hook**: `Hook_V86_Int_Chain` for INT 10h, looked at only in the
  armed VM. Functions known not to touch video memory pass (AH=0Fh,
  01h-03h, 10h, 12h, 1Ah; 4F00h, 4F01h, 4F03h, 4F04h, 4F07h, 4F08h,
  4F09h, 4F0Ah). **Every other function: sync-down before the VBIOS
  runs.** No call after it is needed: the pages are direct, the VBIOS
  draws on the card, and the program's next accesses take pages into
  the shadow again with the card's new content.
- PRE_INT_10_MODE_SET stays as the second notice for AH=00h;
  VESA_CALL_POST_PROCESSING stays for arming after 4F02h. Neither can
  replace the hook: the first covers one function, the second comes
  after the VBIOS has run.
- A program that calls such a function many times a second would take
  and give back pages all the time (each take reads from the card).
  More than `SHADOW_SYNC_MAX` sync-downs in a second (proposed 8) puts
  the VM in "held off", with a log line.
- The chain sees an INT 10h that a protected-mode program issues under
  DOS/32A, as an instruction and through DPMI 0300h (S0). For VBE calls
  VESA_SUPPORT (41) comes before the VBIOS as well.

### 8.2 The bank window in a linear mode

A program that sets a mode with the linear bit and then also draws
through 4F05h and A0000h writes to the card under the shadow.

- INT 10h 4F05h in the armed VM: sync-down and "held off" until its
  next mode set (the hook above).
- The protected-mode interface's bank function does not pass INT 10h;
  its table names ports 3B4h-3DAh only (`docs/hw/display.md` "Set
  Display Start in a DOS box, timed"), so the bank is a CRTC register
  and its write comes through the trap of 3D5h. It is
  CR1C to CR1F (S0, `docs/hw/display.md` "Framebuffer address");
  a write to one of them is treated like 4F05h.

A program in a banked mode (no linear bit) is never armed: section 9.

### 8.3 A second mapping of the window

- **The same range mapped twice** (DPMI 0800h twice, or by the program
  and by a library): by `docs/ddi/runtime.md` section 13 VMM maps a
  physical range once and hands out the same linear address, so both
  are the program's PTEs and both see the shadow. Evidence so far is
  for a program's mapping against the VxD's (the PAT bits), and since S0
  phase `2`: the window mapped twice and a part at an offset are one
  mapping.
- **A mapping with other PTEs** (a range that starts below BAR3's
  upper half or reaches past the VxD's mapping, a VxD of the extender's
  own, any way the assumption fails) would write to the card under the
  shadow. Detection: a hook on `_MapPhysToLinear` (`Hook_Device_Service`),
  installed when the VxD loads with `ShadowLfb` 1: a call whose
  physical range overlaps the window and whose result is not inside the
  VxD's BAR3 mapping is remembered. While such a mapping exists the
  shadow is not armed for any VM, with one error line that names the
  range and the linear address. (A mapping cannot be undone:
  `_MapPhysToLinear` has no inverse; so this lasts until the restart,
  and it says so.)
- Only a range that reaches outside the VxD's mapping of BAR3 can have
  other PTEs (3.1). The hook itself is not tried yet.
- If the hook cannot be installed (unverified service use), phase `2`'s
  result in the VM and on the test PC decides whether the shadow may be
  on without it: gate S4.

### 8.4 V86 programs and the A0000h window

A real-mode program cannot reach the window (it is above 1 MB) and
draws through the bank window. The A0000h pages are V86 pages of the
VM, mapped by the VDD (`_PhysIntoV86` and its relatives) in the VM's
own first megabyte; the shadow touches only the 4096 PTEs of the
system-arena mapping. Banked access is unchanged with the shadow off
(never armed in a banked mode) and causes sync-down with it on (8.2).

### 8.5 Other

- **Two VMs in VBE modes**: one owns the CRTC; the other is suspended
  with its memory saved by the VDD. The shadow belongs to the VM on the
  display, as the flip trap does (`flip_arm` disarms the other).
- **A program that keeps writing after it lost the display** does not
  run (the VDD stops it).
- **4F06h** (logical scan line length) and a display start inside a
  larger virtual screen: the visible range is recomputed from the
  hardware after every VBE call of the armed VM (function 47).
- **A mode whose page is not a multiple of 4 KB**, pages that share a
  4 KB page: section 4.
- **The driver's own code reading the window** (none today on the
  Windows side; `nv50tool vbe-fb` is the Linux tool): would read the
  shadow. The card view is the way to the card.

## 9. What is not affected, and why

- **Windowed DOS boxes**: a windowed VM does not own the CRTC
  (`VDD_Get_VM_Info`: the system VM owns it, `docs/ddi/runtime.md`
  section 13); the VDD virtualises its video memory, and a graphics
  mode set takes the box full screen first (`docs/hw/display.md` "DOS
  programs in graphics modes"). Arming requires the VM to own the CRTC,
  as `flip_arm` does.
- **Text modes and VGA modes** (mode 13h, mode X): no 4F02h with a mode
  from 100h, never armed; their memory is A0000h/B8000h.
- **Banked VBE modes**: armed only when the mode word of the 4F02h has
  bit 14 (the linear framebuffer). Function 47 reports the mode as the
  program gave it (`4103`, `c103`: `docs/ddi/runtime.md` section 13).
  The flip trap and `DosRetrace` work for banked modes as before.
- **The desktop, DirectDraw, Direct3D, OpenGL**: they use BAR1; the
  window's PTEs are direct whenever the desktop is up.
- **`LfbWC`**: unchanged. It makes direct pages fast in rows (pages not
  yet taken, a VM held off, the shadow off). A shadowed PTE has PCD,
  PWT and bit 7 clear: PAT entry 0, write-back (the PAT MSR reads
  `0007010600070106`, `docs/ddi/runtime.md` section 13), over memory
  the MTRRs make write-back. The saved entry that comes back at
  unshadowing carries `LfbWC`'s bits. With `LfbWC` 0 the shadow still
  works: the card view is BAR1.
- **The second screen** (`DosSecond`): both outputs are on head 0,
  which scans VRAM from 0; the shadow changes only who writes there.
  The tick reads head 0's line counter, the head the fold leaves
  running. With head 1 off the same.
- **`DosFlip`'s guard and mirror commit**, **`DosRetrace`**, the
  **second-screen fold**, **PRE_HIRES_TO_VGA's release**: code
  unchanged; the shadow adds calls before the commit and at the
  events of section 7.

## 10. The switches

DWORDs under `HKLM\Software\W98NV50\nv50`, read with the others in
`vxd_minivdd_switches` (at `Init_Complete` and every MODE_SET):

- `ShadowLfb`: 0 (the default until the gates of section 14 have
  passed) nothing of this plan runs; 1 on. Needs `MiniVDD` 1 and
  `DosFlip` 1; with either 0 it is off and the log says why. Turning it
  off while a VM is armed: sync-down, disarm.
- `ShadowLfbKB`: the pool's limit in KB, default 8192 (Duke Nukem 3D
  uses about 3.5 MB). Pages beyond it stay direct, and are not zeroed.
- `ShadowLfbTest`: a test hook like `DosFlipTest`, never set in normal
  use (section 13).

The kit gets `SHADOW1.REG` and `SHADOW0.REG`; the VM `tools/vm/nvreg.sh
ShadowLfb 1`.

## 11. When anything fails

One path for every surprise: **sync-down where the card view is
trusted (else discard), "held off" for the VM or off until the restart,
one `os_err` line that names the cause, the page and the PTE**; the
program goes on with the direct mapping of today. The causes:

- a PTE that does not hold what it should (not present, a frame that is
  neither the window's nor the pool page's): checked at every take,
  every unshadow and, for the visible range, every tick. Off until the
  restart;
- the card view fails its check at arming: off until the restart. The
  check proposed is read-only (a few words of a direct page read
  through the window and through the card view must be equal); a check
  that writes would put a pattern on the screen. S2 reads four words of
  nine pages and relies on S0's written comparison for the rest;
- a pool piece that cannot be allocated: the pages stay direct;
- a second mapping (8.3), a bank call (8.2), too many sync-downs (8.1):
  held off or off as described there;
- a tick that took longer than 2 ms, counted and logged with its
  parts (pages taken, pages copied): the 1.5 ms
  for taking pages is changed from such figures;
- a time-out that cannot be armed (`Set_Global_Time_Out` refuses):
  sync-down and held off, as a page that is drawn into would never be
  shown.

Rule 7 (hangs must be loud): this plan adds no wait. Its loops are
bounded by page counts; the one wait near it is `flip_commit`'s
existing look at the line counter (4000 reads at most).

At disarm one summary line, in the manner of the flip trap's: pages
taken, the pool's size, sync-downs by cause, pages copied at flips and
at ticks, the longest flip copy and the longest tick.

## 12. Costs

Measured figures are named with their source; everything else is to be
measured in the step named.

- **Locked memory**: what the program touches, rounded up to 256 KB,
  plus up to 256 KB of free pool, when pages come by use. **Taking by
  zeroing locks what it takes, used or not**: the driver does not know
  how much the program will use, so it is the whole of `ShadowLfbKB`.
  Duke Nukem 3D at 800x600x8 with its
  seven pages: 3360000 bytes, 821 pages, 3.5 MB with the rounding. At
  most 16 MiB (`ShadowLfbKB`), only while a VM is armed. Bookkeeping:
  48 KB, static (saved PTEs, the pool pages' addresses and two lists of
  indices).
- **The copy at a flip**: one page in rows. Measured: 500 us for
  800x600x8 written a byte at a time through the PAT mapping on the
  test PC (`VBEPACE` phase `m`, 2026-11-19); 0.38 ms in the VM. Through
  BAR1 with `rep movsd` 1.4 us a 4 KB page in the VM, 0.16 ms for the
  whole page (S0), at most 0.26 ms in play; the test PC's figure comes from the driver's log at S5.
  Larger modes scale with the page (1024x768x8: 786432 bytes).
- **Against it**: the program's drawing at memory speed instead of 96
  ns a byte in columns (46 ms a page on the test PC), and its reads. In
  the VM Duke Nukem 3D doubles its frame rate in front of a small mirror
  (`docs/software.md`), and `VBEPACE`'s phase `x` shows 59 frames a
  second instead of 29. The flips of `vnp` are as punctual as without it
  (3577 of 3588 one frame apart, 3574 of 3585 without), and 1 of 14400
  ticks of its 120 Hz timer is late. `ShadowLfbTest` slows all of that
  (52 flips a second, 103 late ticks in 60 s). The test PC's figure is S5's.
- **The copy at a tick**: the dirty pages of the visible range; nothing
  for a program that only flips. Worst case one whole page a frame.
- **The scan**: the visible range's PTEs read once a tick and once a
  flip, 118 for 800x600x8, from memory that is in the cache; plus the
  accessed bits of direct pages (up to 4096 entries while few pages are
  taken; proposed: the whole table at ticks only, the visible range at
  flips). To be measured with the time-stamp counter in S2.
- **Per dirty page**: one `INVLPG`, one page walk at the program's next
  write, one 4 KB copy. The first two are 68 ns in the VM (S0).
- **Taking a page**: 4 KB read from the card, 0.68 ms in the VM, or 4 KB
  of zeros written, 1.4 us there (3.4), which makes about 6 ms for the whole window.
- **Sync-down**: every dirty shadowed page, at most the pool's size in
  rows (16 MiB at the measured 1 ns a byte: 17 ms), plus one `INVLPG` a
  page. At a mode set, a switch, a BIOS draw.
- **The tick itself**: about 60 time-outs a second while a VM is armed.

## 13. Tests

### 13.1 Linux (`make test`)

The page bookkeeping is portable C with the PTEs behind two functions
(read an entry, store an entry), so it runs against an array: the
state machine of 3.5, the visible range and its pages for odd pitches
and straddling pages, take, clean, sync-down, discard, the pool's
limit, every failed check of section 11, the invariant that no entry
holds a pool frame after sync-down or discard. `core/shadowfb.c` and
`core/tests/test_shadowfb.c`, run as GCC and as Open Watcom build it
(rule 2). A random walk of 60000 steps compares what the program reads
and what the card holds with a model after each step. The VxD's part (the
services, the hooks, the time-out) is `vxd/`.

### 13.2 The driver's test hook (`ShadowLfbTest`)

With the value set, after every flip copy and every tick the driver
reads the visible range back through the card view and compares it
with the shadow, and at every sync-down the whole shadow: mismatched
pages are counted and the first is logged with its offset. Reads from
the card are slow; the hook is for the VM and one run on the test PC.

### 13.3 The VM: `VBEPACE` phases that check correctness

New phases (the letters free today: `h t v w n f p c m` are taken,
`docs/tools.md`); each reports to `C:\VBEPACE.LOG` and passes or fails
on its own:

| Phase | What it does | What it shows |
| --- | --- | --- |
| `r` | fills the pages with a position-dependent pattern in rows and in columns, reads everything back, compares; times reads | read-back; the window's read speed (shadow off: the card's) |
| `d`, `g`, `G` | a moving bar drawn into the visible page only, once a retrace, no flip; `g` and `G` with 2560 and 5120 bytes a line | the tick: the bar that stands at the end is whole on the screen; the hook finds no mismatch |
| `x` | pages drawn whole in columns, one colour a frame, then shown: through 4F07h after a wait for the retrace, and through the protected-mode interface without one | no captured frame has two colours; the hook; the frames a second against the shadow off |
| `a` | draws all pages, hidden ones too, waits 20 s for the tester's switch to the desktop and back, then compares every page | sync-down before the VDD's save, the restore, arming again |
| `b` | INT 10h AH=0Eh and AH=13h text into the visible page, then reads the cells' pixels through the window; then draws over them and reads again | 8.1: the hook sees the extender's INT 10h; the BIOS's pixels are in the program's view |
| `2` | DPMI 0800h twice and once at an offset; the linear addresses; writes through one, reads through the others | 8.3 |
| `k` | writes through the window, reads through 4F05h and A0000h, and the reverse | 8.2: sync-down leaves the card as written; the VM is held off after |

Each phase runs with `ShadowLfb` 0 and 1; with 0 it documents today's
behaviour, and a phase that fails with 0 is the test's fault. Also in
the VM: phase `m` with the shadow on (columns at memory speed is the
expected result), `VBEPACE 30 vnp` and `vf` (the flips' figures against
`docs/history/plans/minivdd-plan.md` section 5a), a mode set from a VBE mode to
another and to text, the program killed while armed (the window's PTEs
logged direct afterwards), `tools/vm/dosbox-rt.sh` round trips, the six
gates, and `LFBTEST`.

The VM cannot show the column gain as the test PC has it (its 40 ns a
byte are QEMU's) nor a screen; it shows correctness.

### 13.4 The test PC

In this order, the owner at the screens, each with `ShadowLfb` 0 then 1
on the same boot arrangement:

1. `VBEPACE 10 vmrdx` and phases `a b 2 k`: the log, and for `d` and
   `x` the screen.
2. Duke Nukem 3D, a few minutes of the same level: the driver's split
   of the flips (one frame, two frames), the summary line of section
   11, the owner's eye on pace, wrong frames and sound. The levels of
   `tools/dos/mirrormap` for a small mirror, with `DosFlipRate` or the
   game's DNRATE. Alt+Tab out and
   back in the game; quit to the desktop; start it again.
3. Two or three other DOS games in VBE modes. **None is listed**: Duke
   Nukem 3D is the only DOS game measured in `docs/software.md`, and
   Doom, Doom II and Comanche 3 are only played by hand. The owner
   chooses; wanted are one of each kind, because each exercises
   another path:
   - a game that draws into the visible page or copies a finished
     buffer in rows and does not flip (the tick; the shadow must not
     make it worse). Quake's VBE 2.0 modes are a candidate by repute,
     not by anything in the repository;
   - a game that flips through INT 10h 4F07h rather than the
     protected-mode interface;
   - another Build-engine game (the same column drawing: the gain
     should repeat), and one in a high-colour mode.
   Each goes into `docs/software.md` with what it does (mode, linear or
   banked, how it flips) from the trap's log.
   Comanche 3 and F-22 Lightning II are no candidates: both use the
   banked modes 101h, so the shadow stays off (the test PC, 2026-12-27).

## 14. Steps and gates

| Step | What | Gate |
| --- | --- | --- |
| S0 | Measurements and logging only, no shadow: CR3, CR4 and the window's PDEs in the DOS VM against the load's; the card view (BAR1 against the window in a full-screen DOS box); functions 39 and 43, `Set_Device_Focus`, `VM_Suspend` and the INT 10h chain logged against the VDD's save; whether the chain sees an extender's INT 10h; the bank register's index; a 1 ms time-out's lateness; `VBEPACE` phase `r` (read speed) and `2` (addresses); `INVLPG`'s cost; where `_PageAllocate` may be called during play | every "unverified" of sections 3, 7 and 8 has an answer in `docs/ddi/runtime.md` or `docs/hw/display.md`. **Stop** if nothing precedes the VDD's save, or if the program's PTEs are not the VxD's in the DOS VM |
| S1 | Done: the bookkeeping in portable C with its tests (13.1) | `make test`, `make watcom-check` |
| S2 | Done in the VM, with the flip and tick copies already in: the VxD side: arming, taking pages by use, sync-down at every event of section 7, the hooks, the fallback; `ShadowLfbTest`; the summary line. `ShadowLfb` default 0 | VM: phases `r a b 2 k` pass with the shadow on; the killed program leaves every PTE direct; round trips and the six gates as before |
| S3 | Done in the VM: the flip copy and the tick | VM: phases `d x` pass, the hook counts no mismatch in a 30 s run of each; `VBEPACE 30 vnp`'s late flips not above the figures without the shadow; phase `m`'s columns at memory speed |
| S4 | The owner's decisions (section 15), the kit (`SHADOW0.REG`, `SHADOW1.REG`, the new `VBEPACE`), docs | the points of section 15 answered |
| S5 | In part: Duke Nukem 3D passes on the test PC (`docs/software.md`), without a switch to the desktop. The phases have not run there. The test PC, 13.4 steps 1 and 2 | phases pass; Duke Nukem 3D: the share of one-frame flips above today's 82 %, no wrong frame, Alt+Tab and return right, the owner finds nothing worse |
| S6 | The test PC, 13.4 step 3 | each chosen game runs with the shadow as without, or better; findings in `docs/software.md` |
| S7 | The default: `ShadowLfb` 1 | the owner's decision after S6 |

Findings go where the repository keeps them: hardware and timing into
`docs/hw/display.md`, VMM and VDD behaviour into `docs/ddi/runtime.md`
section 13, games into `docs/software.md`, what stays open into
`docs/open-points.md`.

## 15. Risks, ranked, and what is open

Ranked by what they would cost:

1. **A PTE left pointing at memory that is freed or reused**: silent
   corruption of whatever gets the page. Guards: the count of entries
   that hold pool frames, checked before any free; the pool is not
   freed on the paths where the state is uncertain (a fault, the
   shutdown); every store is preceded by a check of the entry.
2. **Direct stores into Windows' page tables.** The driver does this
   today for one bit (`LfbWC`); here it changes frames, 60 times a
   second it clears bits. If VMM rewrites or reads these entries at a
   time the plan does not know (S0 saw none; the tick's check of
   the visible range finds it afterwards) the shadow is switched off
   for the session.
3. **Old content after a switch to the background**: function 39
   precedes the VDD's save (S0), phase `a` checks it.
4. **The VBIOS or a second mapping writing under the shadow** without
   the driver seeing it (the INT 10h chain not seeing an extender's
   call, a mapping the hook misses): wrong pixels, no crash. Phases `b`,
   `2`, `k`; `ShadowLfbTest` on the test PC.
5. **A frame of lag or a tear for programs that draw into the visible
   page**, and flips a frame late when the copy crosses the take line
   (about 3 % of unsynchronised flips at 0.5 ms). Measured by the
   existing split; the switch stays.
6. **The tick's time taken from the game** (60 time-outs a second, a
   copy of up to a page): bounded and logged; a program that draws in
   rows into the visible page pays a second copy for nothing.
7. **Memory**: up to 16 MiB locked on a machine with little; the limit
   and the direct fallback.
8. **The VM's figures mislead** for cost (every port access and every
   uncached byte is QEMU's there): cost is judged on the test PC only.

Open after S0:

- Duke Nukem 3D at 800x600 copies all 118 pages at every flip: it draws
  the whole page. In the VM, standing still, it runs at 60 flips a
  second with the shadow and without it. The gain has to be looked for
  in front of a mirror and on the test PC.
- After a DOS box is terminated on the display, the next one can hang
  Windows inside the video BIOS. It does so with `ShadowLfb` 0 too.
- `Hook_Device_Service` on `_MapPhysToLinear` (8.3).
- What a clearing mode set leaves on the card (3.4): S2 reads one word a
  page at function 47. The zeroing does not depend on it.
- Whether the program runs between the VBIOS's end and the first function
  47, and when the second comes (3.4). S2 counts the pages that rule 4
  leaves out.
- Whether anything but the CPU changes the accessed bits of these
  entries. Rule 3 is there because it is not known.
- Whether a time-out's callback can interrupt the trap handler: not seen
  in 2584 time-outs beside 3868 flips. The busy flag stays.
- Everything S0 found, on the test PC: S0 ran in the VM only.
- Which other DOS games (13.4), and the default after S6. The owner's.
- Whether a DirectDraw program in the background comes back right after
  the zeroing (3.4), and whether 8 MB is the right limit. The owner
  confirms both before the default changes (S7).

## 16. Rollback

`ShadowLfb` 0 (the default; `SHADOW0.REG`, or `tools/vm/nvreg.sh
ShadowLfb 0`): at the next MODE_SET nothing of this plan runs, and
without a restart of the VxD the hooks of section 8 stay installed and
pass everything through. In the source: one call from `flip_commit` and
its two siblings, one from `flip_arm` and `flip_disarm`, the events of
section 7 in `flip_event`; with `mv_shadow` 0 none of them does
anything.
