# nv50hal.dll: design

This is the technical reference for `hal32/`, the 32-bit DirectDraw and
Direct3D HAL of Windows 98: its contracts with the DirectX runtimes, with
nv50.drv and with nv50core.vxd, the HAL lock and the crash protection,
how surfaces, flips, render targets, Z buffers, textures and shaders are
kept, and the measured facts behind each choice. It is written for
someone changing the HAL or chasing a bug in it. What the folder holds
and how to build and test it is in `README.md`. How it got here, step by
step, is in `history.md`. The runtime's own behaviour is in
`docs/ddi/` (above all `docs/ddi/runtime.md`), the card's in
`docs/hw/` (`docs/hw/2d.md`, `docs/hw/3d.md`, `docs/hw/display.md`), and
the summary of the whole driver in `docs/architecture.md` sections 5-7.

## 1. One image for every process

- **Shared data.** The DLL is linked at image base 0xB0100000 with every
  section shared (`tools/gen/w9xfix.py shared`, checked by `check-shared`
  in `hal32/Makefile`): DirectDraw keeps one driver object with the
  HAL's callback addresses for every process, so one image serves them
  all. Every global and every function-level `static` exists once for
  the whole system. Per-process state (the VxD handle) sits in tables
  keyed by process id.
- **No C runtime.** The shader compiler (`shader/ir`, `shader/frontend`,
  `shader/backend/nv50`) is linked into the DLL with a small C library of
  its own (`crt.c`): memory from the calling process's heap through
  KERNEL32, `memmove`, a heapsort, a `vsnprintf` for diagnostics, and
  `memset`/`memcpy`/`memcmp`, which GCC emits on its own. Not
  msvcrt.dll: the DLL's import table is in its shared data and patched
  once, while msvcrt loads per process. The link uses `-nodefaultlibs`,
  because the gcc driver's `-lmsvcrt` otherwise supplies those functions
  and a second Direct3D process then hangs Windows in its first
  ContextCreate (seen on the card, 2026-11-03). No allocation outlives the
  call that made it: the program cache keeps code in the code buffer and
  copies of the program info and defs.
- **Imports.** The build fails if the DLL imports from anything but
  KERNEL32, USER32 and ADVAPI32 (`check_imports.py --only-dlls`), the three
  that sit in the shared arena on Win98 SE, so the one import table
  holds in every process. ADVAPI32 is there for the registry switches,
  whose functions take no 16-bit thunk and no Win16 lock (the image
  bases and the disassembly: `docs/ddi/runtime.md` section 10).
  KERNEL32's nameless ordinal
  96 (`_ConfirmWin16Lock`, for LockCensus) comes through a small import
  library (`k32ord.def`), and the audit sees it as `KERNEL32.dll #96`.
- **SSE2.** The DLL is built `-march=pentium4 -msse2 -mfpmath=sse`
  (`docs/toolchain.md` "SSE2": the HAL may use it, `core/` and `shader/`
  may not). `DllMain` checks for SSE2 before anything else. The index scans
  (`d3d/idx.h`), vertex copies (`d3d/vtx.h`) and the Z conversion
  (`d3d/zconv.h`) use 16-byte stores.
- **Nothing in a callback may take the Win16 lock.** Callbacks run under
  DirectDraw's and Direct3D's locks, and a thread holding the Win16 lock
  may be waiting for those. With the HAL lock (section 3) the Win16 owner
  may also be a waiter for the HAL lock. KERNEL32 functions that thunk to
  16-bit KERNEL take it (atoms, for one): disassemble before using a new
  one. A `mov cl, n` / `jmp` into the thunk dispatcher gives it away. The
  per-process VxD handle is validated with a marker page and
  `VirtualQuery`, not a local atom (`vxd.c`).
- **VxD handles per process.** A DeviceIoControl handle belongs to the
  process that opened it: the HAL keeps one handle on nv50core.vxd per
  process, in a table keyed by process id (`procs[]`, slots claimed with a
  compare-exchange on their pid, since `hal_log` reaches it without the
  lock), opened on first use with the API version check every client
  does, and closed in `DLL_PROCESS_DETACH`. Buffer objects and channels
  are global in the VxD, so a surface may be freed from another process
  than the one that made it (the runtime does this when a mode change
  loses surfaces).
- **Ownership.** The buffer objects only one process uses (a surface's
  memory, its shadows and Z companions, a texture's copy) are handed to it
  with `BO_OWN` (`vxd_bo_own`): the VxD frees them if Windows destroys the
  process without DirectDraw's cleanup (`vxd/design.md` section 5,
  "Processes and reclaim"). The shared ones (the DirectDraw channel, the 3D buffers) stay
  nobody's. The HAL's own records of such a process (its SURFRECs,
  `vid_used`, contexts, state blocks, declarations) go with DirectDraw's
  cleanup (DestroySurface, ContextDestroy, ContextDestroyAll), and what
  that leaves goes with the sweep 5 s after the process ended (below). A
  late `BO_FREE` of a reclaimed BO logs `BO_FREE N: error 87` and frees
  nothing.
- **The census.** Every SURFREC, context and surface handle keeps the key
  of the process instance that made it (`hal_process_key`, the VxD slot's
  cookie: Windows 98 gives the next process the same pid at once). At the
  outermost entry the HAL looks, at most every 250 ms, for processes that
  opened a VxD handle here and have ended (`hal_process_alive`), and a new
  process that takes a dead one's pid or slot reports it too (`vxd.c`
  `forget`). For each it logs `census: pid P (key K) has ended: ...` at
  once, before the entry that found it runs (often DDHELP's cleanup of
  it), and `... 5 s later: ...` at the first entry after that: its
  surfaces, their video memory, flip chain buffers, shadows, textures,
  contexts with their declarations, shaders and state blocks, and surface
  handles. In the reference VM (2026-12-04) nothing was left 5 s after
  `haltest kill 5`, `haltest abandon`, `ddtest reclaim`, `d3dtest
  exitlive`, `gammatest crash`, `ddtest exclkill` and a killed Motorhead
  whose DDHELP survived, while every process that died inside a
  CreateSurfaceEx of a DX7 texture (`haltest kill` and `haltest endtask`
  with LockHoldMs 2000, 27 deaths) left its four SURFRECs, 28 KB of
  `vid_used`: DirectDraw never completed that surface, so no
  DestroySurface comes for it (the VxD reclaims the BOs).
- **The sweep.** What the 5 s line still finds is freed (`census: pid P
  (key K) swept: ...`) as the fault answers free it: each SURFREC through
  `surf_free` (the DirectDraw channel's fence first, the shadows, the BOs,
  whose `BO_FREE` finds them gone after the VxD's reclaim and is counted
  in one line, and `vid_used`), a flip chain of that process as a whole
  (`chain_free`, GDI's screen back on display), its contexts as
  ContextDestroyAll frees them, its surface handles as DestroyDDLocal
  does (their copies went with the process's heap: only pointers are
  dropped). Each swept surface's DirectDraw global is kept in a ring of
  256 (pointers only, never read): a DestroySurface of one answers DD_OK
  without looking further, since its record's slot may hold another
  surface by then, and a new surface made for the same global drops the
  mark. Measured (the reference VM, 2026-12-04): `haltest kill 5` with
  LockHoldMs 2000 swept each death's four SURFRECs and its leak check
  read 230400 KB free before and after. Four DestroySurface calls that
  came for swept surfaces later found nothing, and `haltest kill 5`,
  `ddtest reclaim` and `gates.sh --hal` kept their leak checks at 0.
- **Attach and detach.** The DLL logs each `DLL_PROCESS_ATTACH` (pid,
  executable) and detach (who is left). On Win98 the one attach of a boot
  is DDHELP.EXE's: applications do not attach or detach, also not one
  killed with TerminateProcess (log of the reference VM, 2026-11-15). The
  processes are kept as pids (`nv50hal.c attached`), and a detach drops
  the ones that are gone (a killed process gets no `DLL_PROCESS_DETACH`),
  logged as `pid N left without a detach`. The 3D buffers go when the
  last attached process detaches, which in practice means they stay for
  the session and the next program reuses them.
- **Logging.** `hal_log` writes a line to port 0xE9 (the VM's debugcon)
  or to the VxD's log ring, whichever the boot has (`LogTo` overrides),
  one `REP OUTSB` per line on the port. It is safe from any number of
  threads (`log_in[]` slots, interlocked) and needs no lock. The D3D
  paths log the first calls in full and then only what is new
  (`D3D_LOG`, a budget), because every byte of debugcon output traps to
  the host.

## 2. The hand-off with nv50.drv

- The shared block (`hal32/nv50dd.h`, 16 KB) is DPMI memory (int 31h
  0501h, which lands in the shared arena) that nv50.drv allocates once,
  with an LDT selector over it: a 16:16 address for DDRAW16 and the
  16-bit side, a flat one for the HAL. It is touched only outside
  interrupt time (nv50.drv mirrors the GDI channel's last fence there
  from `kick()`), so it need not be locked.
- The sequence (`docs/ddi/runtime.md` section 2): nv50.drv answers `DCICOMMAND`
  (`ddhandoff9x.h`) with DDVERSIONINFO, DDNEWCALLBACKFNS (it keeps
  DDRAW16's `SetInfo`), DDGET32BITDRIVERNAME (`NV50HAL.DLL`, `DriverInit`,
  the block's flat address) and DDCREATEDRIVEROBJECT (the current mode
  into the block, `SetInfo`). DirectDraw loads the DLL by that name and
  calls `DriverInit` with the block's address.
- DDHALINFO and its tables contain only 4-byte members
  (`hal32/ddi/ddrawi9x.h`), so the HAL builds them inside the block with
  16:16 pointers made from the block's selector, using the headers that
  `make ddi-check` verifies. nv50.drv needs no 16-bit DDK structures
  beyond a DWORD view of the mode-dependent fields (current mode,
  primary, heaps), which it refreshes on every DDCREATEDRIVEROBJECT (a mode
  change calls it again without calling the HAL).
- The 16-bit side never calls a HAL function: the callback tables hold
  flat 32-bit addresses that DDRAW16 only reads. nv50core.vxd is reached
  by DeviceIoControl and calls nothing in ring 3.
- Not registered, so never called: Unlock, SetColorKey,
  AddAttachedSurface, FlipToGDISurface, the overlay, palette and
  execute-buffer callbacks. An application writes a locked surface after
  Lock has returned, outside the HAL.
- vmdisp9x's `dddrv.c` (16-bit) and vmhal9x's `vmhal9x.c`/`ddraw.c`
  (32-bit) were read as the reference for the sequence. Nothing is
  copied.

## 3. The HAL lock

One global, recursive lock in the DLL's shared data (`lock.h`, used by
`vxd.c`) serialises every entry point for every process. `hal_enter`
takes it and `hal_leave` gives it back around every callback.
`DriverInit` and `DllMain` (attach, detach, `d3dhw_fini`) take it too.
One thread at a time is inside, whatever the runtime's own locks do.

**Why it exists.** The runtime serialises most entries with the Win16
lock, and in every run on record also the ones that arrive without it
(CreateSurfaceEx of DX7 textures and a third of D3D8's, GetDriverInfo
from Direct3D 8): a forced overlap (each such CreateSurfaceEx held 20 ms
beside three other processes for 60 s) logged none
(`docs/ddi/runtime.md` section 5, 2026-11-14). What the lock covers in
practice is a death or a fault inside an entry, the entries outside the
runtime's locks (`DllMain`, `DriverInit`) and the runtimes and programs
not measured. Without it a dead owner left `in_pid` set and the next
process's entry ran into half-written pushbuffer words.

**The primitive.** `struct hal_lock`: `owner` (the owner's thread id, 0
free, the one word taken with a locked compare-exchange), `pid` (the
owner's process id), `depth`, `outer_sp` (the address of the outermost
entry's save area, for the abandon rule), `what` (the outermost entry
point), `t0`, `waiters`, and statistics the owner alone writes
(`n_taken`, `n_waited`, `max_wait_ms`, `n_dead`, `n_stolen`,
`n_abandoned`). Acquire: compare-exchange `owner` 0 -> tid, then `pid`,
`what`, `t0`, `depth = 1`, `outer_sp`. Release: `pid = 0`, then `owner =
0` (a plain store: x86 stores are atomic and ordered), so a waiter that
reads owner, pid, owner again and sees one owner twice never pairs a new
owner with an old owner's pid. Thread ids are system-wide on Win9x
(`docs/ddi/runtime.md` section 10, "Threads, waits and what they cost",
which has the KERNEL32 facts this lock rests on). Recursion is
`owner == tid && pid == GetCurrentProcessId()`.

**Waiting.** A waiter retries the compare-exchange, yields (`Sleep(0)`
four times, then `Sleep(1)`: Windows 98 runs one CPU, so spinning gains
nothing, and `Sleep` takes no thunk and is legal with the Win16 lock held),
and:

- checks at its first failure and every 64 ms whether the owner's
  process is alive (`hal_process_alive`: OpenProcess, GetExitCodeProcess).
  A dead owner is taken over at once (`lock: owner pid N (tid T) died
  inside E after M ms: taken over by ...`).
- logs a loud line after 3 s and every 3 s after that, before anything
  else happens (rule 7): who waits, for whom (pid, tid, entry, depth),
  how long it is held, whether the owner's process lives, the unkicked
  words, and whether the waiter holds the Win16 lock. 3 s is longer than
  any legitimate entry: the HAL's own waits give up after 2 s (fences and
  pushbuffer space). Then the channel is off and later waits return at
  once.
- takes the lock over after 10 s from a live owner (`n_stolen`, a
  second loud line naming both sides). The old owner, should it run on,
  finds `owner != tid` in `hal_leave`, logs it and releases nothing. This
  also ends a deadlock with the Win16 lock (a holder that asks for the
  Win16 lock while the Win16 owner waits for the HAL lock) instead of
  hanging Windows.

There is no fairness (whoever polls first after a release wins).
Contention needs an entry without the runtime's serialisation.
`max_wait_ms` and `n_waited` are logged with the profile summary and at
the last detach.

**The Win16 lock.** The HAL lock is a leaf: its holder waits for nothing
but the GPU (bounded), the VxD (DeviceIoControl), VMM (VirtualQuery, the
registry), its own process heap (`crt.c`) and the runtime's parser
callback. It never takes a runtime lock. The calls the lock itself adds
(GetCurrentThreadId, Sleep, OpenProcess, GetExitCodeProcess,
CloseHandle) have no 16-bit thunk. A waiter that holds the Win16 lock
stops all 16-bit code (GDI, USER) for as long as it waits, which is
bounded by the holder's entry and by 10 s.

**Recursion and abandoned ownership.** No entry calls another entry, and
the parser callback only parses. Recursion is kept for faults and for
call-backs not seen yet. A nested entry is one whose save area lies below
`outer_sp`. Both `flip_poll` and the dead-owner checks run only at depth 1. A
thread that owns the lock and enters again at or above `outer_sp` never
left its last entry (a fault the runtime caught): the entry logs `lock:
pid/tid left <entry> without leaving (a fault the runtime caught?)`,
recovers and starts again at depth 1 without waiting (the abandon rule).
A thread killed inside while its process lives is seen only by the 10 s
takeover (Win98 has no OpenThread), except in `DLL_PROCESS_DETACH` with
`lpReserved != NULL` (process termination: every other thread of the
process is gone), which takes over at once when `pid` is its own. A pid
reused by a new process before anybody looked makes a dead owner look
alive: the 10 s takeover applies.

**Recovery.** Every takeover (dead owner, 10 s, the abandon rule, the
terminating detach) and every fault (section 4) runs `hal_recover` with
the lock held:

1. the unkicked pushbuffer words are dropped (`chan_drop_unkicked`:
   `pb_drop_unkicked`, `st_valid = FALSE`, `d3dhw_state_lost`), so the 2D
   and 3D state is emitted again at the next use.
2. per-call state is reset: `flip_entry`, the profile's stack, a
   DrawPrimitives2's per-call draw state (`d3d_call_forget`), every
   context's dirty bits.
3. one log line with why, who, the entry, how long it was held and the
   words dropped.

Not repaired: a table the dead owner was halfway through (a handle entry
linked into the hash index but not filled, a SURFREC with a buffer object
and no size). The line names the entry point, which names the table.
`DriverInit` also drops unkicked words when it takes over a channel made
by an earlier load of the DLL (`chan_init`, `blk->halChan` set): the lock
lives in the DLL's data and is fresh after a reload, the channel is not.

**What runs without the lock:** `hal_log`, the VxD handle table (slots by
compare-exchange), `hal_process_alive`, and by design the volatile reads
of the channel's REF and the GDI channel's REF and fence mirror. The lock
does not order the HAL against nv50.drv's GDI channel (section 6), does
not cover an application writing a locked surface, and leaves the VxD's
state to the VxD's own interrupt lock.

**Why this primitive.** A named Win32 mutex needs a handle per process
and costs two ring transitions an entry. A critical section in shared
memory has no timeout (`TryEnterCriticalSection` is a stub on Win9x), so
rule 7 cannot be met. A mutex in the VxD costs two DeviceIoControl calls
an entry (microseconds) and a thread blocked in ring 0 with the Win16
lock held is harder to make loud. One lock rather than several: the
entries touch the channel and the tables together, so two locks would be
taken together almost everywhere, and one lock makes "who is inside" one
fact for the loud line, the takeover and the fault handler.

**Cost.** An uncontended acquire and release (GetCurrentThreadId, a
locked compare-exchange, a store, the release) takes 15.4 ns
(`docs/ddi/runtime.md` section 10 has the measurement). 3DMark2001 SE's
score with the lock on and off agrees within 0.05 % (`docs/software.md`
"3DMark2001 SE" Scores, the 2026-11-14 rows). The profile shows lock
waits as `PW_HALLOCK`.

**Switches** (`HKLM\Software\W98NV50\nv50`, DWORD, read at `DriverInit`
and every `ContextCreate`, absent = 0):

- `LockOff` = 1: no lock, and `hal_enter` keeps the detector of before it
  (`in_pid` and the `X (pid a) entered while Y (pid b) is inside for n
  ms` line, `hal_drop_dead_batch` with `chan_drop_dead`: `pid N died
  inside the HAL: M words ... dropped`). For the A/B and to show a race.
- `LockHoldMs` = n: every outermost CreateSurfaceEx stays inside n ms
  (widens the one window known to arrive without the Win16 lock).
- `LockTest` bit 0 with `LockTestPid`: the named process's next
  CreateSurfaceEx returns without `hal_leave`, once (a swallowed fault,
  for the abandon rule and the 10 s takeover, `haltest abandon`).
  `LockTest` is read at ContextCreate because DriverInit runs once a boot.
- `LockCensus` = 1: `hal_enter` counts, per entry point and process, the
  calls that arrive with and without the Win16 lock (KERNEL32 ordinal 96
  inlined from its disassembly), logged at powers of two. The counts on
  record are in `docs/ddi/runtime.md` section 5.

## 4. Crash protection

Every callback the HAL hands the runtime is a `HAL_ENTRY` (`hal.h`):
`hal_call` (`guard.c`) runs `hal_enter`, the body and `hal_leave` inside a
structured-exception frame of its own at `fs:[0]`. A fault inside an
entry does not hang Windows: before the frame, Windows 98 dispatched
the fault on the faulting thread with the runtime's locks held, and the
fault dialog that followed needed USER and GDI, which waited for those
locks (`docs/ddi/runtime.md` section 10). With it the application gets
an error from one call and goes on.

**The frame.** `struct hal_guard` (offsets asserted with `SASSERT`):
`prev` and `handler` (the registration record), `esp` (the trampoline's
stack pointer after its pushes), the entry descriptor `e` (name, body,
fault answer, number), the callback's data `d`, the handler's `stage`,
and the entry's save area (`hal_enter`'s, so the abandon rule compares
addresses inside the guard, at the entry's depth). `hal_call` stores four
words (e, d, stage, save[0]) and calls `hal_guard_run`, a 20-instruction
trampoline written as a top-level `__asm__` (GCC for 32-bit Windows has
no `__try`, and `seh.h` holds its text): it pushes EBP, EBX, ESI, EDI, keeps
ESP in the guard, links the guard at `fs:[0]`, calls the entry, and
unlinks it on the way out. `DriverInit` passes its DWORD as the data.
`DllMain` passes a struct of its three arguments and keeps the SSE2 check
in front of `hal_call`. With `SehOff` set `hal_call` calls the entry
directly.

**The handler** (`seh.h`, a stage machine tested on the host by
`hal32/tests/test_seh.c` and in an ordinary process by
`tools/win98/sehtest`). Before the stages: a record with
`EXCEPTION_UNWINDING` or `EXCEPTION_EXIT_UNWIND` set means a frame above
unwinds through an entry that will never return (one line, the leave
stage, pass on). A code outside 0xC0000000..0xCFFFFFFF (breakpoints,
single step, C++ and application exceptions) passes on. Everything else
(access violation, in-page error, illegal and privileged instruction,
integer and float arithmetic, stack overflow) is taken. `g->stage`
advances before each stage runs, so a fault inside a stage brings the
handler in again (the dispatcher's nested exception reaches the same
frame) and it goes on with the next stage:

1. **Log**, first: `hal_log_fault()` frees the thread's log slots, then
   `FAULT in <entry> (pid, tid): <code> at eip <eip> (nv50hal+<offset>);
   <registers>; stack ...; lock depth; unkicked words; fault n of this
   process, m in all`. The access-violation record's two parameters are 0
   and ffffffff for reads and writes alike on Win98, so they are printed
   raw (`parameters 0 ffffffff`), not as an address. `nv50hal+offset` is a
   function in `build/win98/hal32/nv50hal.map` (the image is stripped).
   Budget: the first 8 faults of a process in full, then one line at
   every power of two, kept per process in a table of 16 keyed by the
   process's VxD slot cookie (`hal_process_key`), not the pid, because
   Windows 98 hands a new process the pid of one that has just exited.
2. **The answer**: the entry's fault answer is written into the
   callback's data (table below). If that faults (the data pointer
   itself is bad) the answer is `DDHAL_DRIVER_NOTHANDLED` (0) with
   nothing written.
3. **Leave**: `hal_leave_fault` (below) and the per-context count.
4. **Unwind**: KERNEL32's `RtlUnwind` calls the handlers of the frames
   below ours (a KERNEL32 call or the runtime's parser callback may have
   one). `RtlUnwind` keeps only ESP and EBP (it returns through VWIN32's
   continue service with EBX, ESI, EDI as it had them), so it is called
   through `SEH_UNWIND_ASM`, which saves the callee-saved registers, with
   its return label as TargetIp (as `__global_unwind2` does).
5. **Resume**: a second line (`FAULT in <entry>: answered 80004005,
   returns 1 (handled); lock given back`, and when the log stage itself
   faulted, this line carries the code and EIP the log stage saved
   first), then `hal_guard_resume` reloads the trampoline's ESP, unlinks
   the guard, runs `fnclex` and `emms` (an x87 stack the fault left
   part-filled: all empty, the control word untouched) and returns the
   answer in EAX with EBX, ESI, EDI, EBP and ESP as they were and the
   direction flag clear.

Nothing in the handler sleeps, thunks, shows a dialog or terminates
anything: `TerminateProcess` inside DirectDraw wedges DDRAW.DLL's other
clients (`docs/ddi/runtime.md` section 10), and the HAL is not loaded
into the application's process, so nothing per process (an
unhandled-exception filter) can be installed from it. The dispatch facts
this rests on are in `docs/ddi/runtime.md` section 10: a fault reaches
our frame first on the faulting thread, also for entries without the
Win16 lock, in DDHELP's thread and inside SetDisplayMode. A handler in
the shared arena with its record on the application's stack is taken.
`RtlUnwind` has no 16-bit thunk.

**Fault answers.** HANDLED with an error, never NOTHANDLED: NOTHANDLED
sends a Blt or a Lock to DirectDraw's emulation, which comes back
through Lock, and makes the runtime free a surface from heaps it does not
have. The numbers are the ones `SehTest` uses.

| No. | Entry | Answer after a fault |
| --- | --- | --- |
| 1 | DriverInit | returns 0 |
| 2 | DllMain | attach FALSE, detach TRUE |
| 3 | GetDriverInfo | `DDERR_GENERIC`, `dwActualSize` 0, HANDLED |
| 4-14 | CanCreateSurface, CreateSurface, WaitForVerticalBlank, GetScanLine, DestroySurface, Lock, Blt, GetBltStatus, Flip, GetFlipStatus, GetAvailDriverMemory | `DDERR_GENERIC`, HANDLED |
| 15-17 | CreateSurfaceEx, GetDriverState, DestroyDDLocal | `DDERR_GENERIC`, HANDLED |
| 18 | ContextCreate | `DDERR_GENERIC`, HANDLED |
| 19 | ContextDestroy | the slot freed if it is still there (`id = 0`, `d3d_decl_forget`), `DD_OK`, HANDLED |
| 20 | ContextDestroyAll | every slot of `dwPID` freed as in 19, `DD_OK`, HANDLED |
| 21-24 | SetRenderTarget, Clear, Clear2, ValidateTextureStageState | `DDERR_GENERIC`, HANDLED |
| 25 | DrawPrimitives2 | `DDERR_GENERIC`, `dwErrorOffset` 0, HANDLED |

Neither runtime destroys a surface whose creation or DestroySurface
failed, so the answers of CreateSurface (the call's list),
CreateSurfaceEx (the local and what is attached to it) and DestroySurface
free what the HAL holds of those surfaces and clear their globals. A
DestroySurface of a flip-chain member frees the whole chain as the body
does. ContextDestroyAll comes from DDHELP for a DX7 process that exits
with its device alive and is not called again, so its answer frees the
pid's slots (32 such slots would otherwise refuse every ContextCreate).
A D3D8 device goes on after a failed DrawPrimitives2: that frame's
Present returns D3DERR_DRIVERINTERNALERROR and the next frames are right
(`haltest fault 25 1`, 2026-11-14), so `DDERR_GENERIC` stays the answer.
What applications see for each answer is in `docs/ddi/runtime.md`
section 10.

**What is restored** (`hal_leave_fault`):

| The entry | What happens |
| --- | --- |
| never got the lock (`save[0]` 0: it faulted waiting in `hal_enter`) | nothing: another thread may be inside |
| outermost, with the lock | `hal_recover` (section 3), the lock given back whatever the depth |
| nested, with the lock | `hal_recover`, then one level given back: the outer entry still runs and owns the lock |
| `LockOff` (`SV_NOLOCK`) | `hal_recover`, `in_pid`/`in_what` restored as `hal_leave` does |

The rows with the lock check `hal_inside()` first: after a 10 s takeover
the late owner does not recover over the new one. A state block that a
faulted DrawPrimitives2 was recording is marked broken and its recording
ended (its last token may be half appended). Not repaired, as after a
death: a table the entry was halfway through, memory the shader compiler
had taken from the process heap. A buffer object a faulted creation had
allocated goes with the process (`BO_OWN`).

**Dead contexts.** `D3DCTX.faults` counts faults of entries 21 to 25 when
the context is found. At 16 (`SEH_CTX_MAX`) the context is dead
(`context n ... is dead`, one line): `ctx_of` returns NULL for it, so its
entries answer `D3DHAL_CONTEXT_BAD` without running, until
ContextDestroy finds it through a lookup that ignores `dead`. DirectDraw
entries are never refused: an application must be able to release its
surfaces and leave. The global count, the last fault's entry, pid and
EIP are appended to the lock's report line.

**Not covered**, by construction: a fault in ring 0 (inside a
DeviceIoControl), a stack that is gone (the dispatcher cannot run),
memory the HAL overwrote before it faulted, a hang without a fault (the
lock's 3 s line and the fence timeouts are for those).

**Cost.** An empty entry takes 2.04 ns called directly, 3.57 ns through
`hal_call` without the frame and 7.72 ns with it: the frame is 4.2 ns
(`SehTest` kind 9, a million calls, 2026-11-14). 3DMark2001 SE scores
about 0.2 % lower with the frame, inside the 0.5 % spread between runs
(`docs/history/benchmarks-2026-11.md`, the 2026-11-14 rows, with the
`ddtest rate` and `d3d8test present` figures). The frame is on by
default.

**Switches** (`HKLM\Software\W98NV50\nv50`, DWORD, read with the lock's):

- `SehOff` = 1: no frame, and a fault hangs as it did before.
- `SehTest` = `kind << 8 | entry` (the table's number, 0: every entry):
  arms the injection when a read finds a non-zero value different from
  the last. `SehTestPid` (only that process, keyed by its slot cookie),
  `SehTestAfter` = n (the fault at that process's (n+1)-th call),
  `SehTestCount` = n (n calls in a row). Kinds: 1 read of 0x10, 2 write
  to 0x10, 3 call of 0xFF0 (EIP outside any module), 4 integer division
  by zero, 5 `ud2`, 6 three method words written and not kicked then
  kind 1, 7 kind 1 with the log stage faulting too, 9 the cost
  measurement, 255 disarm. A read of 0 does not disarm (the victim's own
  ContextCreate reads the switches). The injection point is the end of
  `hal_enter`, matched by the entry's number. A dead context's entries
  are skipped. `haltest fault` drives it (`docs/testing.md`).

## 5. Surfaces and video memory

- Surfaces are allocated by the driver, not carved by the runtime from
  heaps in `vmiData` (vmhal9x's `DDHAL_PLEASEALLOC_*`): CreateSurface
  allocates a VRAM buffer object per offscreen surface (`BO_ALLOC`,
  pitch-linear, `CPU_MAP`), sets `fpVidMem` to its BAR1 address and
  `lPitch` to a multiple of 64 (the 2D engine's rule), and keeps the BO
  handle, GPU address and the last fence of the DirectDraw channel that
  used it in a `SURFREC` that `DDRAWI_DDRAWSURFACE_GBL.dwReserved1`
  points to (index + 1 into `surfs[]`). DestroySurface frees it. There
  are 16384 records (`HAL_MAX_SURFACES`), and each level of a texture
  takes one: Slave Zero's Direct3D renderer holds 7450 in its first
  level. A new one takes the lowest free record (`slots.h`), so walks
  end at the last one in use and the pages behind it take no memory. A
  record is found by its address through a hash index (`d3d/hidx.h`). The
  primary is DirectDraw's (`vmiData.fpPrimary`), which is GDI's screen.
  Flip chains live in the scanout window (section 7). Textures, Z
  buffers and render targets are surfaces like these with GPU-side
  copies (sections 13, 14, 18).
- **Lock** waits for the surface to leave the screen (`flip_wait_for`),
  resolves a render target's shadow into the linear surface, waits for
  the surface's last fence and, when the memory is in the scanout window,
  for the GDI channel, then lets DirectDraw compute the pointer from
  `fpVidMem` (`DDHAL_DRIVER_NOTHANDLED`). A writable Lock marks the
  linear side newer. Lock always waits (no `DDLOCK_DONOTWAIT` early
  return).
- **A render target's Lock goes through system memory**
  (`d3d/shadow.c` `shadow_lock`): every Lock of a surface with a shadow,
  except a Z buffer, a FOURCC surface and a `DDLOCK_WRITEONLY` lock (a
  flip chain's back buffer takes that one too, section 13).
  M2MF copies the locked rows into a buffer in system memory that the
  surface keeps until it is freed (`st_handle`, 3 MB at 1024x768x32,
  outside both budgets), and the Lock returns a pointer into it
  (`DDHAL_DRIVER_HANDLED`). The CPU reads VRAM through BAR1 at about 3
  MB/s and system memory at its own speed: `d3d8test trails` reads a
  1024x768x32 back buffer in 692 ms through VRAM, in 3.5 ms through the
  copy (`docs/software.md` "Grand Theft Auto III"). The Unlock callback
  (`Unlock32`) copies the rows of a lock without `DDLOCK_READONLY` back
  at the last open lock's Unlock, without a wait, and marks the linear
  side newer. A writable lock costs both copies even when the program
  only writes (152.5 against 190.8 frames a second in the scene).
  d3dtest's read-backs of its scenes take this path. With no contiguous
  system memory the Lock logs it and hands out VRAM as before.
- **Two budgets** (`surface.c`). `vid_used` counts the application's
  surfaces against `vid_total()`: the Windows-facing VRAM total (capped at
  256 MB, `docs/architecture.md`) less the window the primary lives in
  (`fbWindow`: 31 MB from the native base, 16 MB on the VBE path).
  GetAvailableVidMem has no heaps to
  look at and asks GetDriverInfo (`GUID_MiscellaneousCallbacks`,
  GetAvailDriverMemory): total `vid_total()`, free that less `vid_used`.
  `vid_gpu_used` counts the HAL's GPU-only copies (texture copies,
  render-target shadows at every sample level, 8x intermediates, Z
  companions, the 3D context's buffers) against the core's VRAM heap
  beyond the BAR1 identity window, the instance-memory carve-out (VRAM /
  16 within 8..16 MB), a 32 MB margin and the Windows-facing total
  (`vid_budget_init`, logged as `VRAM budgets: ...`, and the figures on the
  1 GB card, the logged line and the carve-out are in
  `docs/hw/bringup.md` "Instance memory and the VRAM heap"). What
  Windows sees does not change with the copies. When a copy does not fit,
  textures' copies are dropped first (section 18). One that still does
  not fit is refused with one line, an FSAA level falls back one level.
  The test switch `GpuBudgetMB` (DWORD in `HKLM\Software\W98NV50\nv50`,
  read at DriverInit and at every ContextCreate) caps the copies' budget
  at that many MB (`d3d8test textures` sets it to 48 and removes it).
- **P8 textures live in system memory**: a texture surface with
  `DDPF_PALETTEINDEXED8` gets a `NV50_BO_DOMAIN_SYSMEM` BO (`CPU_MAP`,
  `CONTIG`), its mapping the surface's `fpVidMem`, outside `vid_used`
  like the Z twin (section 14). Lock hands out cached memory and the
  conversion reads it at memory speed (section 18). Without system
  memory from the core the surface goes to VRAM, logged four times
  (`CreateSurface ... P8 texture: no system memory ...`).

## 6. The DirectDraw channel and Blt

- **Its own channel.** DirectDraw has one channel for all processes
  (`NV50_CLIENT_DDRAW`), created by the first `DriverInit`. Its id,
  control page and `struct pb` live in nv50.drv's shared block, which
  outlives the DLL (it unloads whenever no program uses DirectDraw). The
  HAL writes the pushbuffer and kicks `IB_PUT` itself. Every kick ends
  with a `REF_CNT` fence (`pb_ref`), and each surface remembers the last
  fence that used it, for Lock, GetBltStatus and DestroySurface. Sharing
  the GDI channel would need nv50.drv's pushbuffer state in shared memory
  and a lock between 16-bit GDI code and 32-bit HAL threads around every
  write.
- **Waits spin.** No HAL wait for the card sleeps: `chan_wait` polls
  the channel's fence against `GetTickCount` and after 2 s logs the
  fence it missed, has the VxD log the hang state on COM1 (a 50 ms
  `NV50_IOCTL_FENCE_WAIT`) and gives the channel up (`give_up`), so
  later waits return at once (`blt.c`, CLAUDE.md rule 7).
- **Ordering with GDI.** A HAL blit that touches the primary waits for
  the GDI channel's last fence first (as Lock does), and for its own
  fence before Blt returns, so anything GDI does afterwards comes after
  it without nv50.drv knowing about the HAL. Blits between offscreen
  surfaces stay asynchronous. An asynchronous primary would need a
  protocol both sides follow: publishing fences and waiting for each
  other's either races (a kick between the other side's check and its
  publish) or deadlocks (each waits for the other's unsubmitted work)
  without a lock shared by nv50.drv and the HAL.
- **What Blt does on the 2D engine**, and its caps, follow `ddtest`'s
  bltcheck (the HAL on video memory against DirectDraw's emulation on
  system memory, pixel for pixel): DDCAPS_BLT, DDCAPS_BLTCOLORFILL, the
  SRCCOPY ROP, DDCAPS_COLORKEY with DDCKEYCAPS_SRCBLT, DDCAPS_BLTSTRETCH
  with the stretch and shrink FX caps (integer and arbitrary). Not on the
  GPU, so not advertised, and done by DirectDraw's emulation: other ROPs,
  destination colour keys, key ranges, mirroring, keyed blits from
  surfaces with an alpha channel (`docs/hw/2d.md` "DirectDraw on the 2D
  engine" has the engine's side).
- **Colour keys and stretching**: the engine's operations and formats
  for keyed blits, and the emulation's sampling rule the stretches
  follow (with what ddtest accepts where the emulation's own stretchers
  differ), are in `docs/hw/2d.md` "DirectDraw on the 2D engine".
- **System-to-video blits.** DDCAPS_CANBLTSYSMEM with SRCCOPY: every
  plain same-format copy from system memory is done by the CPU
  (`sysmem_copy`), every format including DXT (managed textures,
  section 18), onto every destination: the HAL's surfaces (textures,
  offscreen surfaces, flip chain buffers, render targets with a Direct3D
  shadow, never a Z buffer) and GDI's screen, through the clip list when
  there is one. With the cap set the runtime brings every
  system-to-video SRCCOPY here and one the HAL declines reaches the
  application as DDERR_UNSUPPORTED (stretches, format changes, a
  clipped DXT copy). These copies do not exclude the software
  cursor (the VBE path). The measurements are in `docs/hw/2d.md`
  "DirectDraw on the 2D engine".
- The 2D engine's cached source surface is forgotten after a fill, so a
  later copy never takes a stale source.

## 7. Flips, vertical blank, vsync and the frame limit

`flip.c`'s header comment is the detailed account. This is the contract.

- **The display start.** `SCANOUT_BASE` (the core) writes the start: on
  the native path `HEAD_SET_OFFSET` and an UPDATE on the EVO core channel
  (both heads in one UPDATE with the second screen on), and on the VBE path
  the VGA CRTC start address (CR0D/CR0C/CR35, found with
  `tools/win98/dispprobe`, `docs/hw/display.md`), written through the
  display engine's MMIO mirror, CR0C/CR0D as one dword and read back. No
  VBE call: 4F07 with "wait for retrace" takes 32 ms.
- **Flip chains** live in the scanout window, which is outside the VRAM
  heap and mapped at `fb_gpu` for the 2D engine: the front at offset 0
  (GDI's screen, which is what DirectDraw's primary is), the back buffers
  one 64 KB-aligned frame apart after it. One chain at a time. While one
  exists nv50.drv keeps its SaveScreenBitmap copies out of the window
  (`nv50dd.h` halFlipChain). The window (`fbWindow`) is 31 MB on the native
  path (the 32 MB scanout window from 1 MiB, core.h
  `NV50_BAR1_IDENT_DEFAULT`): three buffers of every native mode up to
  1920x1200x32. On the VBE path nv50.drv caps it at 16 MB, because a
  flip there moves the VGA CRTC start, which nothing has driven past
  16 MB: two
  1600x1200x32 buffers or three at 1280x1024x32. A chain that does not
  fit gets DDERR_OUTOFVIDEOMEMORY, and `ddtest flipat W H BPP BACKS` checks
  one.
- **A new flip chain is black** before the application draws. The
  window holds an earlier chain's frames and nv50.drv's SaveScreenBitmap
  copies (the rows below the screen), and the native mode set leaves the
  front's memory as it was. Grand Theft Auto III presents buffers it
  has not drawn into while it loads. `chain_alloc` fills every buffer,
  the front included, with 0 on the 2D engine after GDI's last drawing
  and waits for the fill, so a Lock or a GDI draw comes after it. A
  Flip never clears. Direct3D 8's Reset makes its chain anew, so the
  buffers are black after a Reset too (`d3d8test stale`, `ddtest`'s
  flip checks). Offscreen plain surfaces, textures and render-target
  textures are not cleared: Direct3D leaves their contents undefined,
  and a game makes thousands of textures.
- **Flip** waits for the target's GPU work, then writes the start, but
  not in the 8 lines before `SCANOUT_STATUS`'s `take_line`. The display
  takes a new start only at its take point (`docs/hw/display.md`: on the
  VBE path when the line counter reaches the picture's height, 33 lines
  before the blank, and on the native path the start of vertical blank),
  so a flip never tears. The flip counts as done once the counter has passed
  `take_line` after the write. A write that may have crossed it counts as
  landed after it. The frame time since the write decides only with a
  frame to spare, because the guest's clocks drift under load
  (QueryPerformanceCounter ran 4 % slow against the host under Donuts'
  load, and GetTickCount is too coarse on Win98), and 100 ms count as a take
  whatever the frame time says. Takes are counted up to
  `NV50_FLIP_TAKES_MAX` (8, `core/settings.h`). After that the start is
  not followed any further (`flip.c` `flip_takes`). Lock and Blt on the buffer
  that is leaving the screen wait until the flip is done.
- **One start pending** at a time, whatever the chain length: a third
  buffer does not queue a second flip (no true triple buffering).
- **A killed program's chain**: DDHELP flips back to GDI's surface and
  destroys the chain through DestroySurface (`flip_reset`), and the sweep
  (section 1) frees a chain an ended process still holds 5 s later. When
  DDHELP ends with the program no entry comes, and the display keeps the
  last frame until the next mode set (`docs/ddi/runtime.md` section 2).
- **No FlipToGDISurface callback** (`docs/ddi/runtime.md` section 2):
  with it the runtime skips Flip for the first flip away from GDI's surface. Without
  it, it returns to GDI's surface with an ordinary Flip, and destroying
  the chain puts offset 0 back on screen (`flip_reset`).
- **Two screens**: with the second screen on, the VxD writes each start
  to both heads in one UPDATE, which completes after the later of the two
  vertical blanks. Nothing here waits on it. Take points, vsync,
  GetScanLine and the frame limit follow head 0 (the primary screen).
- **WaitForVerticalBlank and GetScanLine** use `SCANOUT_STATUS`. Under
  scaling GetScanLine maps the sink's raster onto the desktop's rows.

**Vsync and the frame limit.** The driver's settings (`vsync`
application / on / off and `fps_max`, none or 15..200 fps in steps of 5,
api.h `struct nv50_settings`, read from the VxD with `SETTINGS_GET` at
every chain and Direct3D context and at most every 250 ms while
flipping) and the application's DDFLIP_NOVSYNC / DDFLIP_INTERVALn (DX8:
IMMEDIATE / TWO..FOUR) give each Flip a rule (`core/settings.c
nv50_flip_rule`):

- `takes`: a Flip is held (`DDERR_WASSTILLDRAWING`, and the runtime's
  DDFLIP_WAIT loop retries) until the last start has been taken `takes`
  times, the larger of the application's interval and a frame limit that
  is a whole number of refreshes while flips wait for the display (30 fps
  at 60 Hz, up to 8). "On" ignores the application's flags, while "off"
  ignores them and holds nothing but the limit.
- `latest` (vsync off): **latest wins**. A start the display has not
  taken yet is replaced by the newer target, which is written by the next
  Flip or by the first HAL call after the take (`hal_enter` ->
  `flip_poll`), so one start per frame reaches the display (one UPDATE
  per frame natively, one two-register CRTC write on VBE). A Flip to the
  start written last writes nothing, so two buffers flipped faster than
  the display do not restart the count every other frame. An application
  that stops calling the HAL right after its last flip leaves that frame
  unwritten until its next call (a static "loading" frame drawn once,
  which `ddtest vsync` records as an info line, not a check).
- `nowait` (vsync off): Lock and Blt on the buffer on screen do not wait
  (tearing in its content, as vsync off always meant, while the start itself
  never tears). GetFlipStatus(ISFLIPDONE) answers done.
- `min_us`: a frame limit kept by time (QueryPerformanceCounter, 1e6 /
  fps_max between two Flips let through), where it is not a whole number
  of refreshes or vsync is off: 120 at 60 Hz caps what a game renders
  while the display shows the latest frame each refresh.
  GetFlipStatus(CANFLIP) answers WASSTILLDRAWING until then.

Caps: DDCAPS2_FLIPNOVSYNC and DDCAPS2_FLIPINTERVAL in DDHALINFO and in
D3DCAPS8.Caps2 (Win98 SE's d3d8.dll ignores the driver's
PresentationIntervals and derives them from those two bits,
`docs/ddi/runtime.md`), so the DX8 runtime offers IMMEDIATE and ONE..FOUR,
checked by `ddtest vsync` and `d3d8test present`. Per chain the log shows
the settings (`flip chain: vsync ..., frame limit N fps`), the first two
Flip calls' flags and rule (`at least N us apart` for a time limit), and
at the end `flips: chain done after N flips in T ms (R a second), W starts
written; WASSTILLDRAWING S (L held by the frame limit) ...`. Under
`nowait` that line and the reports every 600 flips count the Blts, fills
and Locks onto memory on screen or about to be (`onto memory on screen
(no wait)`), and the first eight are logged with the line counter.

**A Blt that shows a frame.** Some full-screen programs show their
frames with a Blt from the back buffer onto the primary (Half-Life's
Direct3D renderer). Under vsync "on" that copy waits for the vertical blank
(`blt.c shows_frame`, `flip.c flip_blt_wait`), and the frame limit counts
it. "Application" and "off" leave Blts alone, the frame limit too.

- **Which Blt**: a copy without a colour key from other video memory onto
  the memory on show, over more than half of the screen, by the process
  in exclusive mode. Small Blts, fills, copies from system memory, windowed
  programs and GDI are never held.
- **The order**: the words of the copy are written but not kicked. The
  frame's own work, an FSAA resolve included, is waited for first. Then
  comes the frame limit's time, then the blank, then the kick. So only the
  copy itself runs in the blank: 0.14 to 0.37 ms on a GeForce GTS 250 up
  to 1024x768x32, where the blank of 1920x1080 at 60 Hz lasts 0.66 ms.
  The entry waits for the copy's end.
- **The blank** is where `SCANOUT_STATUS` has the counter outside the
  picture (`core/settings.c nv50_blank_since`). The next one counts from
  the last one's start by time, less an eighth of a frame. A poll that
  misses a blank waits for the next one: the frame is a refresh late but
  whole.
- **The wait is inside the entry**, like WaitForVerticalBlank's, and ends
  after the refreshes the rule asks for and two more. The HAL lock is held
  meanwhile. The answer is not DDERR_WASSTILLDRAWING: a Flip may be
  written at any time after the take point, but this copy only in the
  blank, which a program that asks again now and then would keep missing.
- **Two screens**: the copy follows the primary screen's blank.
- **Direct3D 8's COPY swap effects** in full screen reach the HAL as
  Flips, so they follow the rules above (`d3d8test present`).

The log has the first eight such copies with the line counter, and
`frames shown by Blt` every 600 frames and at the chain's end. Checked by
`ddtest vsyncblt`.

**Settings for one game.** A program may have its own vsync, frame limit,
anisotropy, FSAA and transparency antialiasing (`core/profile.h`, keys
under `Software\W98NV50\nv50\Games`). `hal_settings` returns the general
copy or the program's own (`vxd.c own_settings`):

- **The lookup** (`own_lookup`) runs once per process, at its first
  `hal_settings`, inside an entry and under the HAL lock. It takes the
  program's full path from Toolhelp's process snapshot and compares it
  with each game's `Path` in the registry (`games_lookup` in `games.h`,
  which nv50gl.dll's `DllMain` calls too). It opens no file. A program
  that the snapshot does not name gets the general settings and is not
  looked up again.
- **A program without an entry** takes that of the program that started
  it, or of the one that started that. The nearest entry counts, as a
  whole. The walk uses the same snapshot and only goes to processes that
  stand before the child in it, so it ends, and no newer process is taken
  for a parent (`nv50_process_find`, `docs/ddi/runtime.md` section 10). A
  starter that has ended is not in the snapshot, so its path is lost.
- **After a launcher that has closed** the entry counts whose EXE is in
  the program's folder or in one above it, the nearest one, and none if
  two are equally near (`nv50_path_near`). An entry in a drive's root
  does not count here. A program whose starters all still run up to
  KERNEL32, such as one started from Explorer, never takes this way.
- **Not `GetModuleFileNameA`**: inside an entry it can wait for a thread
  that waits for the Win16 lock the entry holds (`docs/ddi/runtime.md`
  section 10). `haltest first` starts programs that load DLLs and start
  processes during their first entries.
- **The result** stands in `own[]` beside the process's slot in `procs[]`
  and counts only while its cookie is the slot's. The next process gets
  another cookie, also when Windows gives it the same process ID or the
  one before was killed.
- **The game's copy** is made again when the general settings change, so
  a new general value reaches a running game where the game has none of
  its own. A change to the game's own values applies at its next start.
- **On every draw** `hal_settings` compares the process ID and its slot's
  cookie with those it found last (`found`) and asks `vxd_slot`, which
  calls VirtualQuery, only when one differs. A new process with a dead
  one's ID has been through `vxd_slot` before it draws or flips: making
  its context or chain takes its key there, and the dead one's cookie
  goes.
- **Under `LockOff`** every process gets the general settings, since two
  may be inside at once.
- DDHELP, which cleans up after dead programs, has the general settings.
  The flip log names the settings of the chain's last Flip, whoever ends
  the chain.

The log has a line for each process with its path and game (`settings:
pid P is PATH, the game "NAME": vsync 1`, with `started by PATH` before
the name when the entry is another program's), and one with the values it
gets whenever they change.

**Running ahead.** Under latest wins only, a Direct3D frame (a target
with a render-target shadow, whose resolve was just queued) that its rule
lets be written but whose GPU work is not done does not hold Flip: it
waits in `flip_queued` and the first HAL entry that finds the work done
writes its start (often the next frame's first DrawPrimitives2). The next
Flip waits for it (`flip_settle`) before anything else. The `flip_gpu`
waits move from the frame's own Flip to the next one and shrink. The flip
log's `written after Flip returned (run ahead)` counts them. Not under
vsync or a limit counted in refreshes (the frame is held for the display
there anyway, and a resolve from the back buffer would land on screen
while the held start waits), not for DirectDraw-only flips.

**The lead bound.** Without a bound, under latest wins a Flip whose
target is queued or is the start on screen returns without any GPU wait,
so between two take points the CPU submits as many frames as the
pushbuffer holds (3DMark2001's fill-rate tests: tens to hundreds), and
the first write after the take waits for the GPU to get through them:
the animation freezes and jumps, 4-8 starts a second. So every Direct3D
Flip under latest wins first waits for the GPU work of the Flip
`FLIP_LEAD` = 2 flips before it (`flip_lead`, `nv50_flip_lead`): at most
two frames ahead, the GPU always fed, every wait at most two frames
(measured on 3DMark2001's fill-rate tests: `docs/software.md` "Vsync off:
the stutter in the fill-rate tests"). The profile shows the waits as `flip_lead`, the flip log as
`held to 2 frames ahead of the GPU`. A hang at Flip names `PW_FLIP_LEAD`'s
wait in its `fence not reached` line.

## 8. Palettes

The HAL has no palette callbacks. The 9x runtime sets the primary's
palette through DDRAW16 and the display driver's SetPalette whatever the
HAL offers (`docs/ddi/runtime.md` section 2). The speed is made in
nv50.drv's SetRAMDAC (`drv16/design.md` section 7, and for the measurement
`docs/hw/display.md` "Palette"). A texture's palette reaches the HAL in
DrawPrimitives2 instead (section 18, "Paletted textures").

## 9. Gamma

The HAL has no gamma callback: the Win9x DDI has none for the primary's
ramp (DdControlColor is the overlay and primary colour controls,
brightness and contrast, not the ramp). Where each API ends
(`gammatest` passed in the reference VM, 0 failures, 0 skips,
2026-11-10): GDI's `SetDeviceGammaRamp`, DirectDraw's
`IDirectDrawGammaControl` and Direct3D 8's `SetGammaRamp` all end in the
display driver's `DDIGammaRamp`, which nv50.drv exports on the native
path (`docs/ddi/runtime.md` section 11 has what each API does,
`drv16/design.md` section 10 the driver's side). Direct3D 7 has no gamma
API of its own. `gammatest gdi`, `ddraw` and `d3d8` log the caps and
whether each ramp reaches the VxD.

Caps: DDCAPS2_PRIMARYGAMMA (`nv50hal.c`) and D3DCAPS2_FULLSCREENGAMMA
(`d3d/init.c`), both only while nv50core.vxd answers `GAMMA_GET` with
`NV50_GAMMAF_NATIVE` (`hal_gamma()`: the VBE path has no gamma, and an
older VxD without GAMMA_GET has none either). D3DCAPS8.Caps2 comes
from the HAL's D3DCAPS8 (`d3d/init.c` caps8).

The ramp in the hardware (the head's output LUT, its encoding, and when
it goes back to the identity) is `core/disp/design.md` section 10. For
a game: a ramp stays across a mode set while the game holds video
memory (its textures, Z buffers, render targets: the BOs the HAL hands
it with BO_OWN, or the OpenGL ICD's) and goes when the game ends or
releases the last of it. What the runtimes send themselves is
`docs/ddi/runtime.md` section 11: d3d8 sends a game's ramp again after
every Reset, and DirectDraw's SetDisplayMode puts the identity back, so
a DirectDraw game sets its ramp on its new primary again.

## 10. Direct3D: discovery and contexts

- Direct3D lives in `d3d/` of the same DLL. DDHALINFO carries flat 32-bit
  pointers to the global driver data and the DX3 callback table in the
  DLL's shared data. GetDriverInfo answers D3DCallbacks2/3,
  D3DExtendedCaps, ZPixelFormats, D3DParseUnknownCommandCallback,
  Miscellaneous2Callbacks (CreateSurfaceEx, GetDriverState,
  DestroyDDLocal) and GUID_DDMoreSurfaceCaps (cube maps,
  `docs/ddi/runtime.md` section 3). `DDHALINFO_GETDRIVERINFO2` is set, so
  the runtime also asks GetDriverInfo2 (section 20). The sequence was studied
  in vmhal9x (MIT), which keeps its D3D state in a second, per-process
  DLL. Nothing is copied.
- **Contexts** are a global table of 32 (`d3d/context.c`). ContextCreate
  gets the interface version in `dwhContext` (5 DX9, 4 DX8, 3 DX7, 2 DX6,
  1 DX5, 0 DX3) and returns the context id there. The runtime fills the
  DX7 ContextCreate structure (DirectDraw local, surface locals) and uses
  CreateSurfaceEx handles for every interface, DX5 included (Motorhead,
  interface 1, 2026-11-10). A context (`D3DCTX`) holds the render states,
  eight stages of texture stage states (as sent, with DX8 filter values
  mapped to DX7 numbers), transforms, lights, material, viewport, clip
  planes, 16 streams, the index buffer, the vertex layout and shader
  handles, constants, and `struct ff_d3d_state` for the fixed-function
  keys. Dirty groups (`D3DDIRTY_RS`, `_VIEWPORT`, `_VSCONST`, `_PSCONST`)
  mark what the next draw emits.
- The runtime's parser for unknown tokens is kept per process, since it
  lives in each process's runtime DLL (`parsers[]`).
- PsDebug and Profile are read at every ContextCreate (sections 28, 29).

## 11. Surface handles

- From DX7 on, DrawPrimitives2 names surfaces by the handle in
  `lpSurfMore->dwSurfaceHandle`, which CreateSurfaceEx tells the HAL
  (`fpVidMem` 0: the handle goes away). Handles belong to a DirectDraw
  local object (one per process and DirectDraw object), so the table
  (32768 slots in the shared data, two for each surface record: a
  managed texture has a level in system memory and one in ours) is keyed by local and handle, and
  hashed (`d3d/hidx.h`, `hal32/tests/test_hidx.c`): `(DirectDraw local,
  handle)` to a chain of slots. The match is still the entry's own
  fields, so an entry in no chain is found by nothing (`handle N (entry
  M): not in the hash index` if one ever goes missing).
- **Copies of the runtime's locals.** The DX8 runtime's CreateSurfaceEx
  locals do not outlive the call (its system-memory buffers, and its
  video-memory textures, whose global is not the one CreateSurface
  tagged. A vertex buffer read through a dead local hung Windows,
  2026-11-07). The table keeps a copy of every non-flip surface's local,
  global and more structures, with the attach list rebuilt from the
  copies and the HAL's record in the copy's `dwReserved1`. A copy is used
  only by the process whose heap holds it: a lookup from another process
  finds nothing, and an entry that goes takes its copy off that process's
  contexts only (two processes' heaps give out the same addresses). A
  vertex or index buffer's local that is this process's copy (SURFCOPY)
  is not probed with IsBadReadPtr.
- **DestroySurface** finds an entry with a copy by the HAL's record of the
  memory and its address, which the entry keeps itself (`d3d/hown.h`,
  `hal32/tests/test_hown.c`), never by the local CreateSurfaceEx
  brought: that local's address comes back as another surface's local,
  in another process too (`docs/ddi/runtime.md` section 9, with the run
  that showed it). Only an entry without a copy (a
  flip chain member, whose local the table hands out and which therefore
  lives) is found by its local.
- A TEXBLT whose handles do not resolve is logged (`TEXBLT from handle N
  (no such handle) ...: not copied`, the first 8).

## 12. The 3D engine on the DirectDraw channel

- The 3D object runs on the DirectDraw channel (every channel has it
  bound, `core/gr.c`), not on a channel per context. Rendering, the
  shadow copies and DirectDraw's Blt and Flip then stay in one order
  without fences between channels, and Win98 games run one context at a
  time. Contexts share the channel's 3D state. What a context needs is
  emitted when it draws, and a context switch re-emits it (`st.owner`).
- The context's buffers (code, local memory, stack, TIC/TSC tables,
  constants, the vertex ring) are allocated on first use (`d3d/hw.c`) and
  freed when the last attached process detaches (section 1), and `g3d_init`
  is emitted after each allocation. The method sequences are
  `pushbuf/g3d.c`'s, which phase 4 verified on the card.
- `g3d_init` also defines and binds the four constant buffers (`g3d.h`
  `G3D_CB_*`), once: between draws the HAL pushes only `CB_ADDR` /
  `CB_DATA`, as Mesa does for uniforms. Whether re-defining a buffer
  before every upload races a draw still running is not established
  (`docs/hw/3d.md` "Constant buffers").
- After the HAL's own passes (the Z lock's conversion, section 14) or a
  recovery, `d3dhw_state_lost` makes the next draw emit the 3D state
  again.

## 13. Render targets and their shadows

- A linear colour target together with a Z buffer is refused by the G92
  (`docs/hw/3d.md`), so the 3D engine draws into a block-linear shadow of
  each render target (kind 0x70). The linear surface stays what
  DirectDraw, GDI and the display see. Whichever side was written last is
  the newer one, and the 2D engine copies on the DirectDraw channel
  (`d3d/shadow.c`, `blt_copy`), in order with the 3D work and the blits
  around it:
  - before drawing (`d3dhw_bind`): linear to shadow if the linear side is
    newer.
  - a Blt from or onto the surface, a Flip to it, a Lock of it: shadow to
    linear if the GPU side is newer. A Blt onto it and a writable Lock
    then make the linear side newer.
  - a colour fill onto a flip chain's back buffer (`DDSCAPS_BACKBUFFER`)
    with a 1x shadow goes into the shadow (`shadow_fill`, the shadow then
    newer, the linear side copied in first for a fill of part of it). The
    memory gets the frame whole at the Flip's resolve. Under latest wins
    (section 7) the back buffer may still be on screen until the take
    point, or be the start written and not taken yet, and a fill of the
    memory there showed black until the frame's resolve: the Driver
    demo's black band (`docs/software.md` "Driver demo", `d3dtest
    backfill`).
  - a Lock of such a back buffer (`shadow_lock_direct`): the rows go from
    the shadow into the Lock's copy in system memory (section 5) and back
    into the shadow at the last Unlock, past the memory for the same
    reason. With forced or explicit multisampling, on a front buffer and
    without a shadow a Lock resolves into the memory as before. With
    vsync off the frame can then show half written, which is accepted:
    vsync "on" avoids it.
- Shadows follow the memory (`SURFREC`), so flip chains, whose memory
  moves between surfaces on Flip, keep theirs. DirectDraw-only programs
  never get a shadow, and every `shadow_*` returns at once without one.
- **The GDI check.** GDI writes the linear side too where a chain's
  buffer is GDI's screen (offset 0). nv50.drv counts its BitBlt and
  ExtTextOut calls onto the screen while a chain exists (`nv50dd.h`
  gdiScreenDraws, block version 5), and a shadow of that buffer whose
  count moved since it last agreed with the memory drops its draws and
  takes the memory before the next draw or resolve (`d3d/shadow.c`
  `gdi_check`, `d3d8test exit`). The case that needs it, the UT2003
  demo's exit, is in `docs/software.md` "Unreal Tournament 2003 demo
  (v2206)". Drawing that goes to the DIB engine without BitBlt and
  ExtTextOut is not counted.
- A shadow that does not fit the GPU budget is refused (logged), and the
  draws into that target are skipped.

## 14. Z buffers

- **Z32_FLOAT, apart from one case.** Z buffers are block-linear
  Z32_FLOAT (kind 0x40), or Z32_FLOAT with an 8-bit stencil (kind 0x60),
  whatever depth the application asked for (D16, D24X8, D24S8). Mesa's
  kinds for Z16 and Z24S8 are bank-swizzled, which the core does not hand
  out (it has no typed VRAM heap). A float depth buffer is at least as
  precise as 24-bit fixed point over [0, 1] and gives old games more
  precision than they asked for. The one case is a 16-bit buffer that a
  pre-DX7 context binds first: it becomes a scaled 24-bit buffer (below).
  Stencil follows the render states when the Z buffer has it, one-sided
  only (DX7 has no two-sided stencil).
- **ZBIAS** (DX5-DX8, D3DPRASTERCAPS_ZBIAS) is a polygon offset toward the
  viewer: units of -n steps of the Z format the application asked for
  (2^-16 on a 16-bit buffer, 2^-24 on a 32-bit one, on Z32_FLOAT, whose
  unit is 2^-24 over [0.5, 1), and n g integers on the 24-bit buffer
  below) on every interface,
  and a slope factor that depends on the interface (`d3d/zbias.h`, sent
  by `draw.c emit_rs`, the units measured on the card, 2026-11-13,
  `docs/hw/3d.md`):
  - DX7 and DX8 contexts (interface 3 and 4) get factor -n, Wine's
    legacy depth bias (`ref/wine/dlls/wined3d/ffp_gl.c`). The DX7 and
    DX8 games of `docs/software.md` and 3DMark2001 SE ran with it from
    2026-11-13 on, and it stays for them. 3DMark2001 SE's Lobby draws
    its bullet holes alike with factor 0, so no game on record is known
    to need the term either (`docs/software.md` "3DMark2001 SE").
  - Pre-DX7 contexts (interface 0 to 2) get factor 0. On a surface seen
    at a grazing angle the factor's term is many times the units, and
    Motorhead's shadow on the road, ZBIAS 16 through IDirect3DDevice2,
    came in front of its car (`docs/software.md` "Motorhead"). These
    contexts mostly draw on 16-bit Z (the device description below),
    where one step is 2^-16, 128 times the 2 x 2^-24 within which drawn
    depths lie of their plane (`docs/hw/3d.md` "Depth and stencil"). On a
    24- or 32-bit buffer one step is less than that. If a pre-DX7 game
    shows z-fighting there, try a larger step first.
  The decision and its reasons are in `docs/history.md` (2026-12-13).
  `hal32/tests/test_zbias.c` pins the values on every interface.
  d3dtest draws a shadow with ZBIAS 16 on a steep ground under a nearer
  object: through DX6 and DX5 the object stays whole, through DX7 the
  shadow covers it.
- **Most Z buffers cannot be locked** (`DDERR_CANTLOCKSURFACE`, logged):
  24/32-bit, stencil and multisampled ones. A 16-bit one can, because
  games read depth (Motorhead reads the depth at its lights every frame
  for its lens flares, and drew none while the lock was refused) and
  write it (the Shadows of the Empire demo clears its Z buffer through a
  write-only Lock every frame and sends no CLEAR. On a 32-bit Z buffer,
  whose Lock was refused, nothing it draws with the Z test showed).
- **A new Z buffer** holds depth 1.0 and stencil 0 before anything
  else uses it. Its memory and compression tags hold what earlier
  surfaces left there, and as float depth that can be below 0 or NaN,
  which fails every depth test. A fixed-point buffer, as on the cards
  of the time, holds depths from 0 to 1 whatever its memory held. The
  first bind of the buffer, or of its multisampled companion, clears it
  (`d3d/hw.c` `z_define`, `SURFREC.z_undef` and `zms_undef`), unless
  the CPU wrote its depth first through the twin. Max Payne 2 draws its
  logo videos with the depth test on and never clears its Z buffer
  (`docs/software.md` "Max Payne 2 (v1.01)", `d3d8test video`,
  `d3dtest zundef`). A new flip chain's colour buffers are black in the
  same way (section 7).
- **The Direct3D device description offers 16-bit Z only**
  (`dwDeviceZBufferBitDepth` `DDBD_16`, `d3d/init.c`): DX3 to DX6 games
  take their Z depth from it, and the demo took 32 of 16, 24 and 32.
  DirectDraw's `dwZBufferBitDepths` and the ZPixelFormats list keep 24,
  32 and the stencil format for the applications that ask for them.
  A 16-bit buffer is the 24-bit buffer below inside in pre-DX7
  contexts and Z32_FLOAT in DX7 and DX8 ones, both finer than 16 bits
  (`d3dtest legacy` L1).
- **The 24-bit buffer.** A 16-bit Z buffer that a pre-DX7 context
  (interface 0 to 2) binds first becomes a 24-bit integer buffer whose
  depth range is scaled so that g of its integers make one 16-bit step
  (the card's answers in `docs/hw/3d.md` "The scaled 24-bit Z buffer").
  The card then rounds every depth to its grid, so two passes a few ulps
  apart store and compare one value, with early depth rejection and
  per-sample depth kept.
  - **Why.** Half-Life's Direct3D renderer draws a wall twice, the
    texture with Z writes and the lightmap without them under LESSEQUAL
    (EQUAL on alpha-tested surfaces). Its two passes' vertices differ in
    the last bit of y or z (`docs/software.md` "Gunman Chronicles and
    MDK"). A 16-bit buffer of the time rounds both to one step. On
    Z32_FLOAT, which tells them apart, the lightmap fails in short
    dashes over a near wall seen at a flat angle. The G92 has no 16-bit
    depth format.
  - **The choice.** `d3d/shadow.c zeta_z24`, called by `hw.c
    d3dhw_bind` before the buffer's first draw or clear: a 1x buffer
    without stencil, with its lock twin (every 16-bit buffer has one).
    A new BO of kind 0x20 (Z24_S8, no bank swizzle, the untyped heap's)
    replaces the Z32_FLOAT one, `zfmt` becomes Z24_X8_UNORM (depth in
    bits 0-23), `zg` holds g (`D3D_Z24_G` in `d3d/d3d.h`, 4) and
    `zlean` the lean (`D3D_Z24_LEAN`, 1/8 of a step). The twin is
    written into it before the first draw, since a Lock or a depth fill
    may come before the bind. Logged once per buffer. Every other buffer
    keeps the format CreateSurface gave it, and a buffer keeps its
    format for its life.
  - **g = 4.** With g = 1 the buffer is a real 16-bit buffer, and
    surfaces less than a step apart collapse into one. In Uplink an open
    gate slid 6.9 units into a wall 1570 units away (0.73 of a step, a
    step being 9.4 units there) then shows its bars through the wall.
    With g = 4 it stays hidden. A finer grid also splits more pairs of
    passes across an edge, g times as many as at g = 1, which the lean
    below covers.
  - **Everything that reads or writes its depth reads `zg`:** the
    viewport's Z scale and translate and DEPTH_RANGE (`draw.c zrange`,
    `zconv24.h z24_viewport`, 65535 g / (2^24 - 1)), clears (`hw.c
    d3dhw_clear`, `z24_clear`: the integer a draw at that depth stores),
    ZBIAS (`emit_rs`, `zbias.h zbias_offset24`: n g integers, which are n
    16-bit steps at every depth), the Z lock and depth fills (`shadow.c
    zeta_resolve` and `zeta_upload` with `zconv24_to16` and
    `zconv24_from16`: a read rounds to the nearest 16-bit value, a write
    stores v g, CPU only, the card's R16 pass reads Z32_FLOAT only) and
    the companion of a forced FSAA level (`shadow_zeta`: kind 0x20 + ms,
    uncompressed, the core has no compression mode for it). A value
    written through the lock or a depth fill, v / 65535, is the integer
    a draw at v / 65535 stores, so the two meet under EQUAL.
  - **The lean.** A pass with ZENABLE, ZWRITEENABLE off that only
    modulates the stored colour (`draw.c light_pass`: blended DESTCOLOR
    x SRCCOLOR, ZERO x SRCCOLOR or DESTCOLOR x ZERO, a lightmap) leans
    1/8 of a 16-bit step toward its passing side under LESSEQUAL and
    GREATEREQUAL (`zbias.h zbias_lean24`), on the viewport's translate.
    Rounding alone cannot join two depths either side of a step's edge,
    and the lean makes such a lightmap cover its surface. It passes over
    what is stored up to 1/8 of a step behind it and at worst lights a
    surface in front of it slightly wrong. A pass that paints its own
    colour (a decal, a sprite, an additive effect) does not lean, so
    nothing hidden comes through a wall. Under EQUAL, depths either side
    of an edge still differ, and that comparison has no tolerance.
    DEPTH_RANGE moves its near end down (or its far end up) by as much,
    since the card discards depths outside the range under the HAL's
    clip setting. When only the lean changes between draws, `emit_zlean`
    sends the translate and the range alone. With g = 4 the lean is half
    a stored integer, so a leaning pass stores and compares the floor of
    its depth in integers under LESSEQUAL and the ceiling under
    GREATEREQUAL.
  - **Where a 16-bit buffer stays Z32_FLOAT.** A DX7 or DX8 context's
    16-bit buffer is Z32_FLOAT. So is a pre-DX7 context's when its
    24-bit BO or its lock twin could not be allocated, or when it asks
    for 16 bits with stencil, which no entry of the ZPixelFormats list
    offers. Each is logged. On such a buffer depth is plain float: draws
    are right, and two passes a few ulps apart can fail in dashes (the
    reason above). No other design for them is kept.
  - **Contexts of the other family.** A DX7 or DX8 context that binds a
    24-bit buffer uses the buffer's scale, clears, lock, lean and ZBIAS
    steps, with its own slope factor. A pre-DX7 context that binds a
    16-bit buffer a DX7 or DX8 context chose keeps it Z32_FLOAT. The
    first such bind is logged. Through one DirectDraw object an
    application cannot make either: DirectDrawCreate's object gives no
    IDirectDraw7 (`d3dtest legacy` meets E_NOINTERFACE), and the DX8
    runtime makes its own.
  - **Measured** in Uplink against plain Z32_FLOAT and against depth
    rounded in the pixel program, the design of before: no failed
    lightmap pixel at the wall, the gate hidden, `timerefresh` at the
    wall about 20 % above the rounding (`docs/history/plans/z24.md` section 5).
  - `d3dtest legacy` draws through IDirect3DDevice3 and
    IDirect3DDevice2 (`docs/testing.md` 3.2.2,
    `hal32/tests/test_z16rows.c` models the buffer on the scenes' rows):
    - two passes with y 4 ulps apart at the rounding points of the
      card's sub-pixel grid (LESSEQUAL and EQUAL),
    - flat second passes a fraction of a quarter step apart
      (`tools/win98/d3dtest/z16rows.h`): modulating ones either side of
      an edge, within a quarter step, 1.2 quarter steps and a step
      behind, under LESS over themselves, painting ones across the edge,
      at the same depth, a quarter step in front and 0.73 of a 16-bit
      step behind, EQUAL ones,
    - draws at a cleared depth between two 16-bit steps
      (IDirect3DDevice3 only), and just in front of a clear to 1.0,
    - ZBIAS 1 over a surface at 0.1 and 0.4, ZBIAS 1 and 2 at 0.5 and
      0.75 over blockers a quarter step less and more than n steps in
      front,
    - values written through a Lock and by DDBLT_DEPTHFILL, then drawn at
      under EQUAL and LESS, and draws read back through a Lock,
    - one buffer drawn by an IDirect3DDevice3 and an IDirect3DDevice2,
      each of them binding it first.
- **Depths outside [0, 1] and the far plane.** An XYZRHW draw's depth
  is clamped to [0, 1], never clipped: VIEW_VOLUME_CLIP_CTRL is
  `G3D_CLIP_SCISSOR_ZCLAMP` while the viewport is the one for XYZRHW
  vertices, `G3D_CLIP_SCISSOR` otherwise (`draw.c emit_viewport`). A
  quad at z 1.2 or 5 is drawn at 1.0, one at -0.1 at 0.0, a quad whose
  depth runs from -0.5 to 1.5 is drawn whole, and a draw at exactly 1.0
  passes LESSEQUAL and EQUAL over a buffer cleared to 1.0. This is what
  Direct3D does on a device without D3DPMISCCAPS_CLIPTLVERTS, which the
  HAL does not offer (Wine's d3d8 `depth_clamp_test`, recorded on
  Windows). Transformed vertices keep the clip at the near and far
  planes.
  - The pixel program sees the fragment's z as rasterised, outside
    [0, 1] too, and the card clamps the depth it exports.
  - Under `G3D_CLIP_SCISSOR` the card drops every fragment whose depth
    lies outside DEPTH_RANGE, by as little as one ulp, and cuts a
    primitive at 0 and 1 (`docs/hw/3d.md` "Rasterisation and
    interpolation").
  - The runtime of DirectX 7 and before clips XYZRHW primitives itself
    while clipping is on (no D3DDP_DONOTCLIP, D3DRENDERSTATE_CLIPPING
    TRUE): a primitive at or beyond z 1.0 or below 0 never reaches the
    HAL, and one that crosses them reaches it cut. The DirectX 8
    runtime does not.
  - `d3dtest legacy` draws the cases through IDirect3DDevice3,
    IDirect3DDevice2 and IDirect3DDevice7, with the runtime's clipping
    off (judged) and on (reported). `d3d8test` runs Wine's
    `depth_clamp_test`. `shader-gpu msaa edge` judges the setting on
    the card.
- **The Z lock twin.** A 16-bit Z buffer has a linear R16 twin (its
  `fpVidMem`, in system memory when the core maps one, else VRAM in
  DirectDraw's budget) that Lock returns, and an R32 staging buffer in
  system memory. When the buffer was drawn into since the last lock, the
  depth is converted into the twin. After a writable Lock or a Blt
  (DDBLT_DEPTHFILL goes to DirectDraw's emulation, which writes the twin,
  and for a Blt onto part of the buffer the twin is brought up to date first) the CPU
  converts the twin back and M2MF writes the depth before the next draw
  (`d3d/shadow.c zeta_resolve` / `zeta_upload`).
- **The conversion runs on the card** (`d3d/zpass.c`), only inside such a
  Lock (no pass, no allocation, no method for an application that does
  not lock its Z buffer): the depth is bound as texture 0 (TIC/TSC entry
  2047, Mesa's ZF32 sampler view, unnormalised coordinates, point
  sampling, `g3d_tex`'s `G3D_TEX_RECT` and `G3D_TIC0_Z32F`) and one quad
  over the buffer runs the internal program `SH_INT_ZCONV16_FP`
  (`shader/frontend/internal.c`, placed at `D3D_FP_INTERNAL` of the code
  segment, below which the program cache stays), which writes round(z *
  65535) by `zconv.h`'s rule into an R16_UNORM target, block-linear in
  VRAM, made at the first such Lock and freed with the Z buffer (GPU
  budget). No Z is bound for the pass, and the 3D state is emitted again
  at the next draw (`d3dhw_state_lost`). M2MF copies the target into the
  twin in bands of 512 KB of staging rows, each with its own fence. The
  CPU copies each band into the staging rows as the write-back's snapshot
  while the next is copied. The values are bit for bit the CPU rule's on
  1.92 million depths on the card (`shader-gpu zconv`, `docs/hw/3d.md`).
  The CPU conversion (SSE2, `d3d/zconv.h`) stays as the fallback (no 3D
  context, the target does not fit the budget), logged.
- **The write-back** is the CPU's: it converts in bands while the next is
  copied, and the upload copies back only the bands the CPU changed
  (compared row by row with the snapshot).
- **Measured**: the lock's durations per path, the engine throughputs
  behind them and the facts that rule out the other ways are in
  `docs/hw/3d.md` "The 16-bit Z buffer lock" and "Bandwidth and engine
  throughput", and Motorhead's frame rates are in `docs/software.md` "Motorhead".
- A multisampled companion (section 15) is neither resolved nor uploaded.

## 15. Multisampling

A render target's shadow may hold 2, 4 or 8 samples a pixel
(`core/msaa.h`, and the hardware facts (sample table, kinds, MSAA_MASK, the
two-pass resolve rule, the tag budget, CPU_MAP refused with compression)
are in `docs/hw/3d.md` "Multisampling" and "Compression"): a block-linear
surface of (w << ms_x) x (h << ms_y) elements of a multisampled kind
(2x = 2x1, 4x = 2x2, 8x = 4x2), `MULTISAMPLE_MODE` with the targets,
RT/ZETA sizes in elements, the scissors and viewport in pixels.

- **When.** The application asked for a DX8 multisample type on the
  surface (`dwCaps3`, read at CreateSurface into `ms_app`), or, for a flip
  chain's members, the `fsaa` setting forces one (the tab, `nvset fsaa
  app|2|4|8`). Forcing applies to flip-chain members only, not to
  offscreen targets (render-to-texture targets stay exact). The level is
  fixed for the shadow's life: a changed setting applies to the next
  chain.
- **Resolve.** The copy to the linear surface is the 2D engine's bilinear
  resolve (Mesa's `nv50_blit_eng2d` parameters, phase 0 measured, 8x in
  two box passes through a 2w x h intermediate kept per shadow), the copy
  from it a point-sampled replication of each pixel into its block (the
  centre rule). Everything above (who copies when) is unchanged, so Lock
  and Blt of a forced back buffer work unchanged: they resolve, mark the
  linear side newer, and the next draw re-uploads the whole surface. Depth
  is never resolved.
- **Z companions.** A Z buffer bound with a target of another sample count
  gets a companion at that count (`shadow_zeta`, the Z buffer's own size,
  kind 0x40 + ms or 0x60 + ms). The two never share contents (logged once
  per buffer). A companion that does not fit leaves the draw without depth
  (logged).
- **Budget.** Shadows (every level), intermediates and companions are
  counted in `vid_gpu_used` (section 5). A level that does not fit falls
  back one level, logged (`fsaa 8x does not fit ...`). `nv50_fsaa_cost`
  computes what a level takes.
- **Compression.** 4x and 8x 32-bpp colour shadows (kinds 0x78/0x79) and
  4x/8x Z companions are allocated with `NV50_BO_FLAG_COMPRESS`
  (`docs/hw/3d.md`: 3.5x / 5x the colour fill rate at the boot memory
  clock, Z 1.9-3.7x). The 1x/2x and 16-bpp shadows (kind 0x70) are not
  compressed (no gain), nor is the 8x intermediate (read once). A shadow
  is never CPU-mapped, and its first use uploads the whole surface before
  any draw, so stale tag cells are never read. Out of tag cells the VxD
  maps a buffer uncompressed and logs it. A refused compressed allocation
  is retried uncompressed before a level drops. The log names `kind 78
  compressed`.
- **Render states.** `MULTISAMPLE_ENABLE` follows
  D3DRS_MULTISAMPLEANTIALIAS (default TRUE). D3DRS_MULTISAMPLEMASK goes
  into `MSAA_MASK` (bit n: sample n) on the application's own multisampled
  targets, 0xffff on a forced level's (D3D: no effect on a single-sample
  buffer) and for clears (measured at 2x/4x/8x, 2026-11-13). A Clear of a
  multisampled target emits `MULTISAMPLE_ENABLE` 1 first (D3D clears
  before any draw).
- **The screen's edges.** The viewport carries D3D's half pixel (section
  16, "Pixel centres"), so the clip volume's x and y planes run through
  the centres of the viewport's first row and column.
  `VIEW_VOLUME_CLIP_CTRL` is `G3D_CLIP_SCISSOR` (UNK7 alone,
  `pushbuf/g3d.h`): triangles and lines are not cut at those planes, the
  scissor (the viewport in pixels) bounds them at pixel edges, and a point
  whose centre lies outside the viewport is still dropped. Under Mesa's
  other value, 0x1080 (UNK7 | UNK12_UNK1), a primitive over the screen's
  top row or left column keeps only the samples below and right of the
  pixel centres there: a rectangle covering them resolves to half its
  colour at 2x, 4x and 8x and to a quarter in the corner pixel at 4x and
  8x, and a triangle whose vertices lie 1e4 pixels out loses the first
  row even at 1x (`shader-gpu msaa edge`, card B, 2026-12-03). The
  register's measured behaviour is in `docs/hw/3d.md` "Rasterisation and
  interpolation". `d3d8test fsaa` judges four rectangles over the top
  row and left column (pre-transformed from -0.5, untransformed across
  the edges, one from x = -10000) at the full colour on every forced level
  and explicit type: with 0x1080 167 of 16384 pixels are off at every
  level from 2x to 8x, with `G3D_CLIP_SCISSOR` none (VM, card B,
  2026-12-03). `d3d8test taa`'s scenes start at the screen's corner. A
  device with software vertex processing loses those samples in every
  primitive: the HAL offers no guard band (`d3d/init.c` `extcaps`), so the
  runtime itself clips every primitive, pre-transformed ones included, at
  the clip volume before the HAL sees it. A forced level does not show it
  (next point), a level the application asked for does.
- **The first column and row.** Direct3D's pixel centres are at whole
  coordinates, so a picture drawn from (0, 0) starts at the centre of the
  first pixel. At one sample a pixel that covers every pixel. With more
  samples, those left of the first column's centres and above the first
  row's lie outside the picture. A game that never clears leaves an old
  frame in them, and the resolve mixes it in at half weight (Motorhead's
  flickering left column). On a forced level the resolve therefore gives
  the first column, the first row and the corner pixel the mean of the
  samples right of and below the centre alone (`core/msaa.h`
  `nv50_ms_edge_blit`, `shadow.c resolve_edges`): three thin blits after
  the main one, at 8x between its two passes. Nothing moves and no other
  pixel changes. An application that asked for its samples gets all of
  them, since it knows of them. Moving the geometry or its first vertices
  by half a pixel would blur or stretch textures drawn 1:1, and drawing
  such pictures with one sample would take the antialiasing away.
  `d3dtest edges` (interfaces 7, 3 and 2) and `d3d8test fsaa` check
  every edge.
- **Transparency antialiasing** (the `flags` switch `NV50_FLAG_TAA`, the
  tab's checkbox, `nvset taa on|off`, `docs/history/plans/transparency-aa-plan.md`).
  `emit_rs` writes `ALPHA_TEST_ENABLE` and `MULTISAMPLE_CTRL` together
  from one decision, `core/msaa.h` `nv50_taa` (`taa_decide`): with the
  switch on, D3DRS_ALPHATESTENABLE, ALPHAFUNC GREATER or GREATEREQUAL,
  ALPHAREF 64 to 191, blending off or ONE, ZERO with ADD, and a target
  rasterized by 4 or 8 samples (`MULTISAMPLE_ENABLE` 1, the forced level
  or the application's type, not 2x), the draw gets alpha to coverage
  instead of the alpha test, of an alpha the pixel program sharpens
  first with its width from the alpha's derivatives (decided 2026-12-02,
  `docs/history.md` "Decision log"). `TaaVariant` (README "Registry switches") gives the
  plain alpha or a constant width for comparison and debugging. For the
  sharpened alpha `prepare()` asks the same
  decision before it picks the programs (`taa_sharp`): its width and the
  smallest 8-bit alpha the test passes (`nv50_taa_sharp_width`,
  `nv50_taa_pass8`) go into `ff.a2c_*`, which the fixed-function pixel
  key (`a2c`, `a2c_ref`) and an application pixel shader's `ps_a2c`
  option take (`shader/frontend/a2c.c`), so each is a program of its
  own in the cache. Every other draw gets the
  application's alpha test and `MULTISAMPLE_CTRL` 0. `prepare()` reads
  the switch with `hal_settings(FALSE)` (at most every 250 ms) and marks
  the render states dirty when it changed, so a running game follows the
  tab. `zpass.c` sets `MULTISAMPLE_CTRL` 0 with its other resets. Each
  context logs its first decision and each new combination of function,
  reference, blending and samples, at most 16 lines (`taa: context N:
  alpha test GEQUAL 0.502, blend off, 4x: alpha to coverage of the
  sharpened alpha, the test replaced`), and with the switch off one line. The masks it gives are
  `docs/hw/3d.md` "In OpenGL" ("Alpha to coverage's masks"), which also
  says why the 2 x 2 dither stays (no method of this class turns it off).
  DX8 has no alpha to coverage of its own, so no cap changes.
- **Caps.** The DX8 format list offers types 2, 4 and 8 (bit n - 1 for n
  samples, measured, `docs/ddi/runtime.md` section 3) on X8R8G8B8, A8R8G8B8,
  R5G6B5, D16, D24X8 and D24S8 (`wFlipMSTypes` and `wBltMSTypes`), the
  types `d3d8test fsaa` passes explicitly, full screen and windowed.
  GETMULTISAMPLEQUALITYLEVELS is answered "1 level" and logged.
- With `fsaa app` and no `dwCaps3` type every path is the single-sample
  one (`blt_copy`, `MULTISAMPLE_ENABLE` 0 as `g3d_init` left it).

## 16. DrawPrimitives2 and the draw path

- **The token walk** (`d3d/dp2.c`) steps over every token by its DDK
  payload size (`hal32/ddi/d3dhal9x.h`). Primitive tokens carry
  `wPrimitiveCount`, state tokens `wStateCount` records, and the IMM tokens'
  inline vertices start at the next DWORD boundary. Tokens the HAL does
  not know go to the runtime's parser, which says where to resume. A
  token neither takes ends the call with `D3DERR_COMMAND_UNPARSED` and
  `dwErrorOffset` counted from the command surface's start,
  `dwCommandOffset` included: that is where the runtime's execute-buffer
  path takes over (section 24, "Execute buffers"). State tokens only
  update the context's state and dirty bits, while CLEAR, TEXBLT,
  BUFFERBLT and the draw tokens act. SETPALETTE and UPDATEPALETTE keep
  P8 textures' palettes (section 18, "Paletted textures"). UPDATEPALETTE
  is sized as one structure and its entries whatever `wStateCount` says
  (`d3d/paltab.h`). VOLUMEBLT copies volume textures (section 18,
  "Volume textures"). The patch tokens and SETPRIORITY/SETTEXLOD/dirty
  rects are walked and logged but do nothing: patches are not offered.
  The runtimes send clears and render-target changes of every
  interface as tokens. The Clear, Clear2 and SetRenderTarget callbacks are
  registered but never called (`d3dtest entries`, 2026-11-17).
- **Clears** (`d3d/hw.c d3dhw_clear`, `pushbuf/g3d.c g3d_clear`): each
  rectangle through `SCREEN_SCISSOR`. The hardware also bounds the clear
  by viewport 0 (`CLEAR_FLAGS` `CLEAR_RECT_VIEWPORT`, `g3d_init`), and
  `VIEWPORT_HORIZ(0)` is the viewport the last draw emitted, so a Clear
  first writes the clearing context's own viewport there (as
  `emit_viewport` computes it) and the next draw emits its viewport again
  (`d3ddraw_vp_cleared`). Without that a Clear in one viewport after
  draws in another cleared nothing: the DX8.1 SDK's Cull, whose two
  views are the target's halves, showed stale memory in its right view
  and never cleared its left one, and `d3d8test`'s scene of a Clear in
  each half after drawing in the other failed on 14104 pixels (the
  reference VM, card B, 2026-12-03, 0 since).
- **Per draw** (`d3d/draw.c`): bind the framebuffer (`d3dhw_bind`: the
  shadow and the Z buffer or its companion, the linear side copied in if
  newer), bring the textures up to date, pick the programs (fixed-function
  keys from the state through `ff_build_keys`, or the application's
  shaders, section 22), the constants (the fixed-function layout of
  `shader/frontend/ffconst.h`, computed by `tnl.c`, or the application's),
  the render states that are 3D-class state (depth, stencil, blend, alpha
  test, cull, fill, shade, colour mask, polygon offset, point state), the
  viewport, the vertex streams and the primitive. The pushbuffer is kicked at
  the end of the DrawPrimitives2 call or when the vertex ring wraps.
  The first draw with Direct3D's fog on is logged once per context (the
  table and vertex modes, colour, start, end, density, and whether
  table fog of XYZRHW vertices goes by z or w), and
  ContextDestroy's line counts the draws with fog: whether a game asks
  for fog at all is read there.
- **Pixel centres.** D3D's half-pixel offset is in the viewport
  translation for all vertices. XYZRHW vertices go through the
  fixed-function vertex program's screen-to-clip mapping (`ffconst.h`),
  which the viewport transform maps back to D3D's screen coordinates
  plus half a pixel, so D3D's integer pixel centres land on the
  hardware's. XYZRHW z is the depth itself. For untransformed vertices
  clip z [0, 1] maps to the viewport's MinZ..MaxZ (ZRANGE). The viewport
  is emitted again when a draw switches between the two kinds. The clip
  leaves x and y to the scissor, the viewport in pixels (section 15, "The
  screen's edges").
  `PIXEL_CENTER_INTEGER` only changes the fragment position input, not
  where pixels are sampled.
- **The nudge of pre-DX7 contexts.** Contexts of interfaces 0 to 2 get
  their geometry 1/128 pixel further up and left (`D3D_LEGACY_NUDGE`,
  `emit_viewport`). A game that draws a texture 1:1 with its corners on
  pixel centres puts every pixel centre on a texel's corner, where D3D's
  arithmetic takes the texel right of and below it. The card's
  interpolated coordinate lands a hair under the integer and takes the
  texel before it (`docs/hw/3d.md` "Rasterisation and interpolation"),
  so the Shadows of the Empire demo's font lost a column or a row in
  most glyphs (`docs/software.md`). With the nudge every such pixel centre
  lies inside its texel. The nudge is two steps of the card's 1/256
  sub-pixel grid and leaves the coverage of edges along rows and columns
  through pixel centres as the top-left rule has it. Its price is the
  fill rule on other edges that pass within 1/128 pixel of a pixel
  centre: a slanted edge through pixel centres gains or loses those
  pixels, and a minified NEAREST sample moves by 1/128 of a pixel's
  texels. Measured with the nudge on a DX7 and DX8 context for the
  experiment: d3dtest's exact fill-rule scene draws 16 of 3150 pixels
  it should not, 18 scenes differ from the RGB device in 1 to 5
  pixels, and d3d8test's 4096x4096 texture sampled at every 64th
  texel's centre gives the next texel (the test PC, the 8800 GT,
  2026-12-13). Every triangle of a context moves alike, so shared
  edges stay without cracks and without pixels drawn twice. That is
  why the nudge is one value for a whole context, in the viewport, and
  not a texture-coordinate offset or a value that follows the filter. A bilinear sample
  at 1:1 moves 1/128 of a texel, its weights by at most 2/256. Wine's
  OpenGL path used the same offset for every draw before it measured
  one per GPU (`ref/wine` `adapter_gl.c`
  `wined3d_adapter_find_fill_offset`, -1/64 in units of half a pixel).
  DX7 and DX8 contexts draw without it: there the exact fill rule is
  what d3dtest's and d3d8test's scenes back, and no game of
  `docs/software.md` is known to draw 1:1 with NEAREST and its texel
  corners on pixel centres through these interfaces. A game that does
  shows lost or doubled columns and rows in its text. The nudge then
  goes to every context, with the 20 checks above changed to what the
  nudge draws and the "texel corners on pixel centres" scene added for
  DX7 and DX8. Backed
  by `d3dtest legacy`'s "texel corners on pixel centres" scenes on all
  three interfaces, at rhw 1 and 0.0001.
- **Faces.** With `SCREEN_Y_CONTROL` 0 window y is D3D's y, and
  `FRONT_FACE` CW selects D3D's front faces: D3DCULL_CCW culls back
  faces, D3DCULL_CW front faces.
- **Flat shading** (D3DSHADE_FLAT) is done by flat pixel-program inputs,
  not by `SHADE_MODEL` FLAT alone (which is still set): the hardware holds a flat colour at the
  provoking vertex's c / w under a perspective read, which is right only
  where every vertex has the same w (`docs/hw/3d.md`). The pixel key's
  `flat` and, behind an application's pixel shader, `sh_parse_opts.ps_flat`
  make COLOR0 and COLOR1 flat inputs (`d3dtest` scenes `flat_w`,
  2026-11-17).
- **Lines** are drawn with the hardware's (GL) rules. D3D draws the last
  pixel (LASTPIXEL) and picks rows differently in places: 11 pixels of
  `d3dtest`'s line scene differ, reported as a known gap.
- **The vertex ring.** Each DrawPrimitives2 call's vertices (system
  memory) are copied once into a 16 MB VRAM ring of four 4 MB segments,
  each guarded by the fence of its last use. The runtime hands over whole
  vertex buffers with T&L, so a call may take a whole segment. IMM tokens
  copy their inline vertices separately.
  - A DX6 or DX7 call copies only the vertices its tokens use, from the
    lowest to the highest (`dp2.c vertices_used`), and the hardware's
    vertex array starts that many vertices before the copy. The DX6
    runtime hands over its whole 32768-vertex buffer with every call of
    Half-Life's Direct3D renderer while the tokens draw a few hundred.
    Uplink's `timerefresh` at its first room: 421 to 429 frames a second
    copying the used range, 26 to 28 copying the whole buffer (the VM,
    2026-12-18). A call with a token only the runtime parses copies all
    of `dwVertexLength` as before.

## 17. Vertex layouts, streams and indices

- **One layout type** (`D3DVLAYOUT`, `d3d.h`) serves FVF codes and DX8
  declarations: per input its stream, offset, components and the
  hardware's attribute format. CREATEVERTEXSHADER without code parses
  the declaration into a table keyed by (context, handle), 512 entries
  in the shared data (`decl8[]`). SETVERTEXSHADER copies the layout into
  the context (an FVF code is parsed there). The parser knows every DX8
  data type (FLOAT1-4, D3DCOLOR, UBYTE4 as USCALED, SHORT2/4 as SSCALED)
  and SKIP, while CONSTMEM and EXT are skipped. For fixed-function processing the
  DX8 runtime accepts only the FVF's types and refuses SKIP (d3d8test's
  probe, 2026-11-07). A programmable vertex shader fetches every type
  on the card: SKIP, UBYTE4, SHORT2 and D3DCOLOR inputs read back right
  (d3d8test `scene_vs_types`, part of every gate run). Blend weights,
  tweening and the tessellator are refused (not advertised).
- **Streams.** A DX8 draw (DRAWPRIMITIVE and relatives) copies, per
  stream the layout reads, the vertex range it uses into one vertex-ring
  allocation (each stream 16-byte aligned), and binds one hardware vertex
  array per attribute at its stream's copy plus the element's offset, with
  that stream's stride. All streams start at the same vertex index. The
  tokens that give stream 0's start in bytes (DRAWPRIMITIVE2,
  CLIPPEDTRIANGLEFAN, DRAWINDEXEDPRIMITIVE2) give the others theirs as
  that offset over stream 0's stride. Inputs a program reads that no
  stream supplies get (0, 0, 0, 1), diffuse white.
- **Short strides** are accepted (DX8 does not check them): the elements
  read into the next vertex, past the buffer's end as 0.
- **User-memory streams** (SETSTREAMSOURCEUM) have no size the runtime
  tells (DX8 calls carry `dwVertexLength` 10 whatever they draw,
  `docs/ddi/runtime.md`): each draw reads exactly its vertices, stride
  bytes each, so nothing past the application's last vertex (`DP2 ctx N:
  ...: stream S from user memory: ...` logs the first eight).
- Vertex and index buffers stay in the runtime's system memory (no
  execute-buffer callbacks), and section 27 says why there are no VRAM copies.

### Indices

- Indices are pushed inline as `VB_ELEMENT_U16` words (U32 for an odd
  last one, or for 32-bit indices), rebased to the copied range, 16 bytes
  at a time with SSE2 (`d3d/idx.h`, `hal32/tests/test_idx.c`). DX7
  indexed tokens go in packets of up to 2047 words. INDEXEDTRIANGLELIST2
  and INDEXEDLINELIST2 use `VB_ELEMENT_BASE` for their start vertex. There
  is no GPU index fetch. 32-bit indices are supported (`MaxVertexIndex`
  0xFFFFF).
- The index range is scanned on the CPU: DRAWINDEXEDPRIMITIVE's
  MinIndex/NumVertices are not used, since a range wider than the indices
  copies more vertices than the scan finds (applications pass 0..all of
  the buffer) and a narrower one draws spikes (vertices outside the copy
  read as (0, 0, 0, 0)).

## 18. Textures

- **Surfaces and copies.** Textures stay DirectDraw surfaces,
  pitch-linear, one per mip level, so Lock and Blt need nothing new. The
  3D engine samples a block-linear copy of the whole chain
  (`d3d/texture.c`), laid out as Mesa lays out a 2D miptree: per level the
  tile mode from its height, the pitch aligned to 64 bytes, the rows to the
  tile height. The copy is made when a draw first samples the texture. A
  level is copied again (2D engine, raw bytes) before the next draw that
  samples it once it was written: `SURFREC.cpu_written` is set by a
  writable Lock and by a Blt onto it, and a texture that was rendered into
  is resolved from its render-target shadow first. The copies run on the
  DirectDraw channel ahead of the draw, and a Lock waits for them (the level's
  `last_seq`). Freeing a texture waits for the fence of its last draw
  (kicked first if that draw has not gone out yet).
- **The fence of a draw** is known only once the draw is written. Between
  the bind of its first texture and its last method, a later stage's
  upload or resolve and a part of the vertex ring taken again each kick
  the channel. So `d3dtex_drawn` notes the fence, for the copies and the
  TIC entries of all stages the program samples, after the draw's
  methods. What `d3dtex_bind` notes covers the upload alone. Until the
  draw is noted, its textures are the ones of the draw being built.
- **Records, copies and entries.** A texture's record lives as long as
  its surfaces, and there are as many records as surfaces
  (`HAL_MAX_SURFACES`), so the records never run out first. Its copy and
  its TIC entry are caches. A copy is dropped when the GPU's budget runs
  short (`vid_gpu_room`, section 5), the least recently used texture
  first, and made again from the surfaces at its next draw
  (`textures: copies dropped: ...`, logged eight times). A texture loses
  neither while queued work samples it (its last draw's fence) nor while
  the draw being built uses it (the last texture each stage looked up).
  The number of live textures is bounded by the surfaces' budget, which
  CreateSurface reports to the runtime. A texture that still cannot be
  drawn (a format the driver does not sample, a top level that is not
  the driver's surface, an incomplete cube, no room for its copy) is
  logged once for each reason (`texture not made ...`) and once for each
  context and handle (`ctx N stage S texture handle H: not drawn: ...`).
- **Shared with the OpenGL driver.** The layout arithmetic (level
  offsets, tile modes, pitches, the face stride, the copy's size), the
  formats' hardware side (TIC word 0, block size, the 2D engine's
  raw-copy format) and the TIC and TSC words are `pushbuf/g3d_tex.c`,
  built from API-neutral descriptions (a format and a 2D/cube/rect geometry,
  or filters, wrap per axis, anisotropy, LOD bias and range, border colour,
  the cube clamp as `G3D_SAMPLER_CUBE`). The Direct3D side is
  `d3d/texmap.h` (header only): the DirectDraw formats with the `g3d_tex`
  format of their copy, and `texmap_sampler`, the stage's states as a
  `g3d_sampler` (D3D's filter and address numbers, MAXMIPLEVEL as the
  lower LOD end, the ARGB border colour, PsDebug's POINT and CLAMP, the
  forced anisotropy). `texture.c` keeps the surfaces, slots, TSC cache,
  bindings and uploads, and `zpass.c` builds its depth entries with the same
  functions. `hal32/tests/test_texmap.c` holds the result to what
  `texture.c` wrote before the move (`tests/tex_old.h`), word for word over 17 formats, 650250 layouts, 2601000 TIC
  and 2100676 TSC cases and zpass's 8836, and checks digests recorded
  from the old code.
- **TIC and TSC.** The tables hold 2048 entries each (entry 2047 is the
  Z lock pass's, 2046 the opaque black an application's pixel shader
  samples in a stage without a texture, as DirectX 8 and 9 have it). TIC
  entries 0..2045 go to textures as draws bind them:
  a texture without one takes a free entry, else the least recently bound
  entry no queued work reads, whose texture loses it and takes another at
  its next bind. Only when queued work reads all of them does the HAL
  wait, for the least recently bound one. Mesa's `nv50_screen_tic_alloc`
  hands its 2048 out the same way, round robin. Sampler states become TSC
  entries through a cache of 512. When it is full the HAL waits for the
  channel and starts again. The CPU writes an entry only while no queued
  work can read it, with the one exception below, and `TIC_FLUSH`,
  `TSC_FLUSH` and the texture cache invalidation precede the draw that
  first uses a new entry or new texels. `d3d8test textures` draws 3000
  textures twice, the second time in reverse order (the VM, 2026-12-18).
- **A full TSC cache can give a draw the wrong sampler.** `sampler()` in
  `texture.c` then waits for `halLastSeq`, the last fence that went out,
  and does not kick. Draws still in the pushbuffer, and the stages
  already bound for the draw being built, name entries that are written
  again. It takes more than 512 different samplers, and no game is known
  to use that many. The repair is a kick before the wait, and the
  earlier stages of the draw bound again.
- **Formats** as listed to the runtime: A8R8G8B8, X8R8G8B8, R5G6B5,
  A1R5G5B5, A4R4G4B4 (Mesa's TIC words for the matching gallium formats),
  DXT1-5, the bump formats V8U8, L6V5U5, X8L8V8U8, Q8W8V8U8 and
  V16U16, and last P8 (before DX8, with `PalTextures`, below). Volume
  textures: the RGB formats and DXT1-5 (below).
- **DXT1-5** are listed as FourCC codes in DDHALINFO and as texture
  formats. The surfaces hold rows of 4x4 blocks packed one after the
  other (as applications copy them), and `lPitch` is the whole size
  (DirectDraw reports it as `dwLinearSize`, Windows' behaviour per Wine's
  tests, `docs/ddi/runtime.md`). The block-linear copy is made from
  blocks as if they were BGRA8 pixels (8 or 16 bytes = 2 or 4 pixels) in
  Mesa's layout from the rows of blocks. Rows that are not 64-byte aligned
  (levels under 32 texels for DXT1, 16 for DXT3/5), which the 2D engine
  does not take, are realigned by the CPU into the vertex ring first.
  DirectDraw's Blt is not offered for compressed surfaces.
- **Bump maps.** V8U8 and X8L8V8U8: du, dv signed, luminance unsigned in
  .z through the TIC's per-component types and swizzle. The bump-env
  matrices and luminance scale/offset go to the pixel program's aux
  c-space (constant buffer 2). V16U16 textures are logged at creation with
  the other signed formats. **L6V5U5**: the G92 reads its 5-bit du/dv
  unsigned (B6G5R5, `docs/hw/3d.md`), so its block-linear copy is
  X8L8V8U8, converted by the CPU at every upload (`d3d/texconv.h`,
  `hal32/tests/test_texconv.c`: D3D's normalisation as Windows drivers do
  it per Wine's test_signed_formats, 15 -> 1.0, -16 -> -1.0, negative v ->
  v * 8, positive v -> v * 8 + v / 2, luminance round(L * 255 / 63)). The
  surface keeps its 16-bit texels, so Lock, Blt, TEXBLT and managed
  textures need nothing else. The rows are read from the surface's
  mapping (uncached video memory, and a 256x256 map is 128 KB) into a buffer,
  converted into the vertex ring in bands of up to 1 MB, and copied by the
  2D engine into their rows of the copy (`blt_copy_rows`). Backed by
  `d3dtest bump` (its L6V5U5 scenes) and d3d8test's texbem with an L6V5U5
  map.
- **Cube maps** use Mesa's layout (faces in D3D's order, each a mip
  chain, face stride = the chain aligned to level 0's tile), with mip
  levels in every format. DirectDraw creates them in video memory only
  after GetDriverInfo(`GUID_DDMoreSurfaceCaps`) reports DDSCAPS2_CUBEMAP
  (`docs/ddi/runtime.md` section 3). A cube texture is always sampled
  CLAMP_TO_EDGE on u, v and w: on the G92 a WRAP cube face filtered
  LINEAR pulls in the same face's opposite edge (`docs/hw/3d.md`), and
  WRAP is D3D's default (`d3d8test` "cube map: WRAP addressing renders as
  CLAMP_TO_EDGE", 2026-11-15).
- **A lower mip level or a cube face set on its own**: no runtime hands
  one to the HAL. DX7's SetTexture succeeds and binds texture handle 0
  (seen on the card, 2026-11-10), D3D8 takes only whole textures, so the
  stage samples nothing, logged once per context and handle (`texture
  handle 0: no texture ...`, or `a lower level or cube face of another
  texture` should a handle of one ever come). A texture whose lower level
  became the top of a texture of its own first keeps only the levels
  above (logged: `level N ... is already the top of a texture of its
  own`).
- **Managed textures** (DDSCAPS2_TEXTUREMANAGE): the runtime copies the
  system-memory original into its video-memory copy with a DirectDraw
  Blt. DirectDraw's emulation cannot blit bump formats (the draw then
  fails with E_NOTIMPL), so the HAL offers system-to-video blits
  (DDCAPS_CANBLTSYSMEM, SRCCOPY) and does plain same-format copies onto
  its textures with the CPU (section 6).
- **TEXBLT** (IDirect3DDevice7::Load) copies with the CPU, level by level
  (the rectangle halved per level), since its source is usually a
  system-memory texture. A destination handle of 0 (preload a managed
  texture) does nothing, as the runtime manages textures here.
- **Anisotropic filtering.** The TSC takes D3DTSS_MAXANISOTROPY when the
  min or mag filter is ANISOTROPIC (Mesa's nv50 encoding: 2/4/8 -> level
  >> 1 with the trilinear optimisation bits, 12 -> 6, 16 -> 7). The
  driver's `aniso` setting (2..16, from the tab or `nvset aniso`) raises a LINEAR
  or ANISOTROPIC minification to at least that level, while point minification
  stays. It is read through `hal_settings` in every sampler build, so it
  reaches a running game within 250 ms. Caps: MaxAnisotropy 16,
  RASTERCAPS_ANISOTROPY, MIN/MAGFANISOTROPIC (not for cubes), backed by
  `d3d8test aniso` and `d3dtest aniso`.
- **Projected texture coordinates.** `D3DPTEXTURECAPS_PROJECTED` is
  advertised: without it the runtime strips D3DTTFF_PROJECTED and the
  count before the driver sees them.
- **Sizes that are no powers of two.** `D3DPTEXTURECAPS_NONPOW2CONDITIONAL`
  is in the DX8 caps, which DirectX 9 reads too: one level, CLAMP, no
  DXT, render targets included. DX5 to DX7 programs do not see it. Backed
  by `d3d8test limits`.

### Volume textures

DX8 and DX9 programs only. A8R8G8B8, X8R8G8B8, R5G6B5, A1R5G5B5, A4R4G4B4
and DXT1-5, powers of two up to 512 a side, mip levels, WRAP, MIRROR and
CLAMP in the third direction. No anisotropic filtering, also when the
driver's setting forces it, no border colour, no render targets. What the
runtime sends is in `docs/ddi/runtime.md` 9. Backed by `d3d8test volume`.

- **Memory** (`surface.c`): a level is one surface with its slices one
  after the other. `SURFREC.depth` and `slice` keep their number and
  size, and the runtime gets the size in `lSlicePitch`.
- **Lock** of a box returns the address of the box's first texel
  (`d3d/volume.h`). DirectDraw knows rectangles only.
- **VOLUMEBLT** (`d3dtex_volume_blt`) is copied by the CPU like TEXBLT,
  in every level both volumes have.
- **The copy the card samples** has the block-linear 3D layout
  (`g3d_tex_level3d`), and `upload` fills it slice by slice through the 2D
  engine. A slice of a small level that does not start at a multiple of
  256 bytes goes through the vertex ring, since the 2D engine takes no
  other start.
- `d3dtex_target` says `IR_TEX_3D`, which the pixel program's key
  carries, so one shader has a program for each kind of texture.

### Paletted textures

The card samples no indexed format, so a P8 texture's block-linear copy
holds its palette's entries as A8R8G8B8, and the CPU converts the
indices when a level or its palette changed (`texmap.h` row `P8`,
`TM_CONV_P8`, `pushbuf/g3d_pal.h`).

- **The switch.** `PalTextures` (`SETTINGS.md`, read at every
  DriverInit and logged when its value changes), 1
  or absent, offers P8 at the end of the DX5-7 list and sets
  `D3DPTEXTURECAPS_ALPHAPALETTE` (section 25). 0 hides them, and P8
  textures are then not drawn (`its format is not one the driver
  samples`). A change is in force after a restart.
- **Not for DX8 programs.** They take other formats where P8 is missing,
  as on cards without it, and gain nothing from it. 2 offers
  `D3DFMT_P8` (`fmt8[]`) and the cap to them too, for `d3d8test p8`.
- **The palettes** come from the DP2 tokens of every interface, DX5 to
  DX8 (`docs/ddi/runtime.md` 6, "Palettes"). `d3d/pal.c` keeps them in a
  table in the shared data (`d3d/paltab.h`, 4096 palettes for all
  processes, 4 MB), keyed by the DirectDraw local and the palette handle:
  the 256 entries as given, the alpha flag and a generation that only a
  real change moves. The `G3D_TF_BGRA8` words are kept for 64 palettes and
  made again for others. Grand Theft Auto III has a palette for each
  texture, over 512 at once (`d3d8test p8` draws with 3000). `SETPALETTE` binds a
  palette to the texture's top level (`SURFREC.pal_*`) and sets the alpha
  flag from `DDRAWIPAL_ALPHA`. A DX8 palette always has alpha.
  `UPDATEPALETTE` writes entries. DestroyDDLocal and the process census
  free a local's or a process's palettes. A full table leaves the new
  palette's textures white, logged.
- **The conversion.** `d3dtex_bind` compares the palette's generation
  with the one the copy was made with and marks every level written on a
  change. `upload_conv` converts each written level from the surface's
  rows into the vertex ring, and the 2D engine copies the bands into the
  copy, after a `GRAPH_SERIALIZE` when queued draws still sample the old
  copy. So a palette change costs nothing until a draw samples a texture
  of it, and each texture drawn converts once: `d3dtest palanim`, 16 of
  64 textures of 256x256 drawn a frame, 300 frames, converts 4800 levels
  and adds 1.6 to 1.7 ms a frame (the VM, 8800 GT, 2026-12-21). A Lock,
  Blt or TEXBLT converts the level it wrote. Mip levels take the top's
  palette. A texture no `SETPALETTE` named samples opaque white, logged.
- **Managed textures and TEXBLT.** The runtime announces the video copy's
  palette with its own `SETPALETTE`, so the copy converts like any P8
  texture. Blt and TEXBLT copy the indices.
- **Colour keys** of a P8 texture are indices: the key is the entry of
  the key index, all four channels (section 24). Another entry of the
  same colour is discarded too, logged once.
- **What it costs** is counted (`P8 conversions` in the profile, section
  29) and logged per context at ContextDestroy (`ctx N: P8: ... levels
  converted`). The first conversion of a context logs `texture: P8 ...
  draws paletted textures`, which shows the games that take the path.
- **Not offered:** `D3DFMT_A8P8`, P8 cube maps and volume textures, 1-,
  2- and 4-bit palettes.

## 19. Transform and lighting

- The HAL reports D3DDEVCAPS_HWTRANSFORMANDLIGHT, 8 active lights
  (directional, point, spot), texture coordinate generation, material
  sources, vertex fog and the local viewer, so the runtime offers the T&L
  HAL device. Vertex blending is not offered (`wMaxVertexBlendMatrices`
  0).
- SETTRANSFORM (DX7 numbers 1-6 and 16-23, and DX8's 256+n), CREATELIGHT,
  SETLIGHT and SETMATERIAL fill the context's state (`d3d/tnl.c`). Before
  a draw of untransformed vertices the vertex program's constants are
  computed from it as `ffconst.h` prescribes (normative for every value):
  matrices as columns, WORLD(n) * VIEW with the normal matrix from the
  4x4 inverse, lights in view space in the order `ff_build_keys` gives,
  the table-fog depth select from the projection. Lights live in 128
  slots keyed by the application's index (`D3D_MAX_LIGHTS`, `d3d.h`),
  and higher indices are ignored.
- **User clip planes** (6): SETCLIPPLANE planes are in world space, moved
  to view space with the inverse of VIEW. The vertex programs write one
  `IR_SEM_CLIPDIST` output per enabled plane, which the linkage maps
  right after the position (`SEMANTIC_CLIP`, `CLIP_DISTANCE_ENABLE`), as
  Mesa does. With a vertex shader bound the planes are in clip space, as
  D3D has it: uploaded unchanged to the vertex aux c-space, the shader's
  epilogue writes dp4(oPos, plane) (`shader/frontend/d3dsm.c`), and the
  enable mask is part of the program key. The four d3d8test scenes "vs_1_1: ...
  clip planes" (oPos.w 2, WORLD and VIEW not identity, planes
  changed between draws) pass (reference VM, 2026-11-15).
- The DX6-and-older interfaces have no hardware T&L: the runtime lights
  with its own DX6 rules (attenuation included) and sends TL vertices
  (`shader/frontend/design.md` section 8).

## 20. The DX8 interface

- **A DX8-level driver** (DDI 8, as vmhal9x): `DDHALINFO_GETDRIVERINFO2`,
  and GetDriverInfo2 answers DXVERSION, GETD3DCAPS8, the DX8 format list
  and multisample quality levels. Every other query (GETD3DCAPS9
  included) gets `DDERR_CURRENTLYNOTAVAIL`. The 9.0c runtime serves
  ddraw, d3d8 and d3d9 applications through this one driver, and is
  expected to convert DX9 calls onto the DX8 token stream itself, so that
  DX9 applications run with the DX8 feature set (not verified:
  `docs/ddi/runtime.md` section 8).
- **D3DCAPS8** is the DX7 caps in the DX8 layout plus BLENDOP,
  COLORWRITEENABLE, `MaxStreams` 16, vertex shader 1.1 with 256
  constants, pixel shader 1.4 (`MaxPixelShaderValue` 8), `MaxPointSize` 64
  with `D3DFVFCAPS_PSIZE`, 32-bit indices, DDCAPS2_FLIPINTERVAL and
  FLIPNOVSYNC in Caps2 (section 7). D3DPTEXTURECAPS_TRANSPARENCY is masked
  out of D3DCAPS8 (bit 0x8 is not defined in DX8, which has no colour
  keying).
- **DX8 filter values.** DX8 contexts (ContextCreate interface 4 and 5)
  send D3DTEXF_* filter values. They are mapped to the DX7 numbers the
  sampler code reads (the DX8 defaults arrive as MIPFILTER 0, which DX7
  does not have).
- The per-draw paths of DX8 (streams, declarations, user memory) are in
  section 17, state blocks in section 21, shaders in section 22.

## 21. State blocks

- State blocks (DP2 STATESET) are the driver's job on the DX8 runtime,
  for non-pure devices too (OptimizedMesh: 116446 in one context).
  Between BEGIN and END the recordable state tokens are copied raw into
  the block and not executed (as vmhal9x). EXECUTE replays them through
  the normal token path. CAPTURE rewrites each recorded value from the
  context's current state (render states, stage states from a copy kept
  as the runtime sent them, before the DX8 filter mapping, viewport,
  Z range, material, transforms, lights, clip planes, the shaders and
  their constants, streams, indices). CREATE (pure devices only) is
  logged, not done.
- A MULTIPLYTRANSFORM is never recorded, it executes: D3D8 applies
  MultiplyTransform at once even while recording (Wine's
  test_multiply_transform, the card, 2026-11-10, `docs/ddi/runtime.md`).
  The D3D8 runtime hands a block over whole at EndStateBlock
  (`docs/ddi/runtime.md` section 5).
- **The arena** (`d3d/sb.h`, `hal32/tests/test_sb.c`): blocks live in a
  1 MB arena in the shared data, compacted when full. Each context
  records into its own block, so any number of contexts may record at
  once and a recording spans DrawPrimitives2 calls. A recording grows at
  the arena top. One that is not at the top when it grows is first moved
  there, its old place a gap the next compaction closes. Compaction walks
  the blocks in (offset, index) order (an empty live block once made the
  old "lowest block at or above top" loop for ever). A full arena marks
  only the growing block broken, and a block a faulted DrawPrimitives2 was
  recording is marked broken too (section 4).

## 22. Application shaders and the program cache

- **Tokens** (`d3d/shader.c`). CREATEVERTEXSHADER (with code) and
  CREATEPIXELSHADER hand the driver the shader's tokens. They are kept in
  one 2 MB arena in the shared data, up to 1024 entries, by (context,
  kind, handle), a vertex shader's declaration before its code (its
  CONSTMEM constants apply at SETVERTEXSHADER). Each entry has a serial.
  When the arena is full it is compacted. Still full or out of entries,
  the creation is logged and draws with the handle are refused.
  Deleting the bound pixel shader returns the context to the
  fixed-function pixel stage, as Wine's d3d8. Deleting the bound vertex
  shader drops its program and layout, so draws with it are skipped
  until the next SETVERTEXSHADER. A context's shaders go at
  ContextDestroy. The program cache identifies a shader by its serial,
  never by its handle, so a reused handle never finds an old program.
- **Compiled at the draw.** The programs are compiled at the draw that
  uses them, with the state they depend on, as a key (`UKEY`): the
  entry's serial and `sh_parse_opts`:
  - pixel shaders: per stage the bound texture's target (2D or cube:
    none samples like 2D, one program, not two) and whether
    D3DTTFF_PROJECTED is set (ps 1.0-1.3 sample the texture bound to
    stage N). The option `ps1_max_value` is 8.0, since ps 1.4 is
    advertised and every 1.x shader then gets [-8, 8]
    (`shader/ir/design.md` section 10, Wine's cnd_test). The options also
    hold the fog stage D3D runs after a ps 1.x shader (`ps_fog`, from
    the fixed-function key builder's mode, its constants in the aux
    c-space), the 16-bpp dither after it (`ps_dither`), flat colour inputs
    (`ps_flat`), and PsDebug's compiler bits for a ps 1.4 (section 28).
  - vertex shaders: the user clip-plane mask (`vs_clip_mask`, CLIPDIST k
    = dp4(oPos, plane k)) and the point-size clamp epilogue
    (`vs_psize_clamp`, section 23).
  D3D does not add specular after a pixel shader, while the
  fixed-function pixel program behind a vertex shader does (Wine's
  test_specular_shaders, recorded on Windows). A fixed-function vertex
  program in front of an application's pixel shader outputs every
  declared texture coordinate set. A shader that does not compile is
  logged once with the token that failed (`3D: application's pixel
  program does not compile: ...`) and its draws are skipped.
- **Inputs.** With a vertex shader the declaration's elements are
  registers v# as given, of any type (SKIP included). A DX8 vs_1_1
  without `dcl` reads its inputs as semantic GENERIC with index v#, which
  binds to that register (`draw.c elem_for`). Other inputs bind by
  semantic.
- **Constants.** SETVERTEXSHADERCONST fills 256 vec4, SETPIXELSHADERCONST
  8. They are uploaded through `sh_nv50_build_user_cb` (defs patched, ps
  1.x values clamped) into constant buffer 0 or 1, and the aux c-spaces
  (buffers 2 and 3) carry bump-env, fog, point-size and clip-plane values
  (`shader/backend/nv50/design.md` section 1). Only the words that differ
  from the HAL's copy of each buffer go out (section 26).
- **The program cache** (`d3d/draw.c`, `get_prog`): 512 programs, fixed
  function and application ones alike, keyed by stage, kind and the key's
  bytes (the fixed-function key, or the `UKEY`), found through a hash
  index (`pushbuf/pcache.h`, which OpenGL uses too). Code goes into a 1 MB
  segment for the vertex programs and a 512 KB one for the pixel programs
  (`G3D_VP_SEG`, `G3D_FP_SEG`: no geometry programs run, so the vertex
  programs have their segment too). The HAL's internal programs sit at
  `D3D_VP_INTERNAL` and `D3D_FP_INTERNAL`, 12 KB below each segment's end,
  the last 4 KB being the prefetch pad. The table entry keeps a copy of
  the program info and up to 96 defs (no pointer into a process's heap).
  When there is no free place or no gap for the code, the programs used
  longest ago go, one by one (`make_room`). Their code is overwritten, so
  the GPU must be done with it: a program not looked up for 64 kicks has a
  fence that nearly always has passed, a younger one waits for everything,
  the pushbuffer's draws kicked first. The log says
  `3D: program cache full: N dropped so far`. A five-minute
  match of the UT2003 demo with 12 bots needs 271 programs, with 505 KB
  of vertex code. **The memo**: for each lookup kind (stage,
  fixed-function or application) the program found last is compared
  first, in full, before the hash and the walk: most draws ask for the
  same programs as the draw before (3DMark2001 SE's game tests,
  2026-11-18: the hash and the walk had grown with OpenGL's key fields to
  20 % more `prog` time, 0.8 % of a high-detail frame). The full compare
  means a dropped program is never handed out. The fixed-function keys'
  layout is shared with the OpenGL driver, and `test_ffkeys` holds a digest of
  Direct3D's programs to show OpenGL's fields change none of them.
- The application programs compiled are logged, the first 64
  (`3D: application's pixel shader (serial N): program M, ... PsDebug
  x`), with the state each pixel shader was compiled for.

## 23. Points

From Mesa nv50's rasterizer state (`nv50_sprite_coords_validate`,
`fp_linkage_validate`):

- The size is the vertex program's point size output where there is one
  (`SEMANTIC_PTSZ` from the linkage): the fixed-function vertex program
  writes it for every point list (D3DRS_POINTSIZE or the vertex's PSIZE,
  POINTSCALE_A/B/C for untransformed vertices, clamped to POINTSIZE_MIN
  and the smaller of POINTSIZE_MAX and 64, `ffvs.c gen_point`). An
  application's vs 1.1 has its oPts clamped the same way by a front-end
  epilogue (`sh_parse_opts.vs_psize_clamp`, the bounds in the aux c-space
  at `IR_AUX_PSIZE`, and Wine clamps gl_PointSize alike). A vertex shader
  without oPts draws at `POINT_SIZE`, D3DRS_POINTSIZE clamped by the HAL
  (MAX wins over a larger MIN, as Wine). 64 is Mesa's `max_point_size`
  for nv50 (`D3D_MAX_POINT_SIZE`).
- A point that can be other than one pixel (a size other than 1, PSIZE,
  scaling, oPts) and every sprite is drawn with `POINT_SPRITE_ENABLE`:
  GL's sprite rasterization, the square [x - s/2, x + s/2) under the fill
  rule, which is D3D's, while GL's plain points round their size. Plain
  one-pixel points, and every other primitive, keep `g3d_init`'s state.
- D3DRS_POINTSPRITEENABLE: `POINT_COORD_REPLACE_MAP` replaces every
  component of each texture coordinate the pixel program reads by the
  point coordinate (s, t, 0, 1) (`sh_nv50_linkage.point_coord_map`).
  `POINT_SPRITE_CTRL` origin UPPER_LEFT puts (0, 0) at the point's first
  window row, D3D's top.
- PsDebug bit 10 (0x400) switches `POINT_RASTER_RULES` from OGL (Mesa's)
  to D3D for every point draw, should the squares come out a pixel off
  on the card (rnndb: "affects at least X coord mode").
- d3d8test's `points:` scenes back `MaxPointSize` 64 and
  `D3DFVFCAPS_PSIZE` (rule 1).

## 24. Legacy Direct3D, dither and colour keying

DX5 and DX6 games are supported without costing DX7+ contexts anything:
nothing of this runs per draw, and DX7+ contexts are untouched.

### Pre-DX7 contexts

ContextCreate interface 1 and 2 (IDirect3DDevice2/3, `d3d/legacy.c`,
tables in `d3d/legacy.h`, tested by `hal32/tests/test_legacy.c`): the
runtime passes such an application's DX5/DX6 render states through, so
`d3d_set_rs` maps the texture ones to stage 0 the way Wine's ddraw
(`d3d_device3_SetRenderState`) does, checked against Wine on 2026-11-10
(vmhal9x's `MesaApplyDX5TexBlend` departs from it where it looks wrong,
`legacy.h`):

- TEXTUREHANDLE binds stage 0.
- TEXTUREMAPBLEND: DECAL and COPY = SELECTARG1 texture for colour and
  alpha. MODULATE = texture x current with the texture's alpha if it has
  an alpha channel or, on P8, an alpha palette, else the vertex's.
  MODULATEALPHA = both multiplied. DECALALPHA = BLENDTEXTUREALPHA with the vertex alpha. ADD = texture +
  current with the vertex alpha. DECALMASK and MODULATEMASK ("not
  supported", DX6 SDK) as DECAL and MODULATE, not advertised.
- TEXTUREMAG/MIN to MAG/MIN/MIPFILTER (MIPNEAREST point + nearest level,
  MIPLINEAR bilinear + nearest level, LINEARMIPNEAREST point + between
  levels, LINEARMIPLINEAR trilinear). TEXTUREADDRESS(U/V), BORDERCOLOR,
  MIPMAPLODBIAS and ANISOTROPY to the stage-0 states of the same name.
- The last write wins, so a runtime that translates as well (as it did
  MODULATE for Motorhead) is followed. MODULATE's alpha is chosen again at
  every stage-0 texture change, and an ALPHAOP the runtime writes is
  replaced by that choice while stage 0 still looks like MODULATE
  (`legacy_fits_modulate`). An application setting stage 0 otherwise is
  left alone.
- Ignored (the hardware does what they ask, or they need a state that is
  logged): TEXTUREPERSPECTIVE, MONOENABLE, ZVISIBLE, SUBPIXEL(X),
  FLUSHBATCH, TRANSLUCENTSORTINDEPENDENT and the stipple pattern words.
  Not drawn (no caps bit claims them) and logged once when set to other
  than their default: ANTIALIAS, WRAPU/V, LINEPATTERN, ROP2, PLANEMASK,
  STIPPLEDALPHA, STIPPLEENABLE, EDGEANTIALIAS. D3DRS_WRAP0-7 and its DX5
  form WRAPU/V are not emulated (`shader/frontend/design.md` section 8).
- COLORKEYENABLE goes the DX7 way (below). ZBIAS has the DX7 units and
  no slope factor (section 14).
- Their geometry sits 1/128 pixel further up and left than a DX7
  context's, the execute buffers' (interface 0) too (section 16, "The
  nudge of pre-DX7 contexts").

### Execute buffers

IDirect3DDevice (DX3, ContextCreate interface 0) draws through execute
buffers, and the runtime hands each one to DrawPrimitives2 with
`D3DHALDP2_EXECUTEBUFFER` (`dwFlags` 2): the command surface is the
application's execute buffer from its instruction offset
(`dwCommandOffset`), the vertices the runtime's TL buffer of 2048
(FVF 0x1c4), which the runtime's PROCESSVERTICES fills. The DX3 instructions
POINT, LINE, TRIANGLE and STATERENDER have the numbers and layouts of
the DP2 tokens POINTS, INDEXEDLINELIST, INDEXEDTRIANGLELIST and
RENDERSTATE (`D3DOPCODE`, `ddi/d3dlegacy9x.h`). The rest are the
runtime's (`docs/ddi/runtime.md` section 7):

- **PROCESSVERTICES and the other front-end instructions** come back:
  the runtime's parser refuses them (`D3DERR_COMMAND_UNPARSED`), the HAL
  returns the call with that and the instruction's offset from the
  command surface's start, and the runtime does it and calls again from
  the next instruction. An offset counted from `dwCommandOffset` makes
  the runtime fail the Execute (it returned 1, nothing drawn). The
  Shadows of the Empire demo, whose buffers start at offsets up to 16660,
  ended at Play so (`docs/software.md` "Star Wars: Shadows of the Empire
  demo").
- **EXIT (11)** ends the walk, and what follows it is not drawn (as in
  the DDK's Permedia3 sample driver, quoted in vmhal9x's
  `mesa3d_draw6.c`). Handed back at the right offset the runtime ends the
  buffer as well, so ending it here only saves a call per Execute.
- **STATERENDER's states** also go into the runtime's array
  (`lpdwRStates`, states below 256), as the DDK asks for execute buffers
  only. States from 256 on (D3DSTATE_OVERRIDE_BIAS overrides) are
  ignored.
- **Table fog of execute buffers** takes w = 1 / rhw, whatever the
  projection (`draw.c` `rhw_fog_w`). A DX3 game that transforms its
  vertices itself sets no projection, so the context keeps the identity
  and the w range 1 .. 1, which in a later context means z fog. Such a
  game gives FOGTABLESTART and FOGTABLEEND in units of view depth, for
  the hardware of its time, which fogged by w. Shadows of the Empire's
  Echo Base asks for LINEAR 16 .. 165, and fogged by z (0 to 1) it
  showed no fog at all (`docs/software.md` "Star Wars: Shadows of the
  Empire").
- **Table fog without a projection** goes by z in a context of DX5 or
  later, as Windows does it (Wine's `test_table_fog_zw`), unless that
  fog stays below 1/8 at every z from 0 to 1 (`draw.c` `z_fog_unseen`).
  Such a fog is meant in units of view depth and takes w = 1 / rhw.
  Thief II sets EXP with a density of 0.01: at most 1 % fog by z
  (`d3dtest` TF and `d3dtest legacy` L2/L3 table fog lines).
- Tested by `d3dtest legacy` L1: buffers with PROCESSVERTICES between
  the states and the triangles, one with a triangle after its EXIT, and
  the Z buffer of the device description's deepest depth cleared through
  a write-only Lock (2026-12-06). L1's table fog lines (also in `d3dtest
  fog`) draw LINEAR, EXP and EXP2 and the game's values through one
  execute buffer without a projection, fogged by w (the test PC, the GTS
  250, 2026-12-14).

### Dither

D3DRS_DITHERENABLE (every interface): the 3D class has no dither switch
(rnndb, Mesa nv50), so the pixel program dithers, last, after the fog
stage: a 4x4 ordered (Bayer) dither from the fragment position
(`shader/frontend/dither.c`). `prepare()` puts the render target's class
into `ff.rt_dither` by the format the 3D engine renders (`sh_fmt`:
B5G6R5 -> 565). The fixed-function key's `dither` and,
behind an application's ps 1.x, `sh_parse_opts.ps_dither` follow
`ff_dither_mode` (DITHERENABLE on and a 16-bpp target). The HAL renders
every 16-bpp target as B5G6R5, so 565 is the only class it sets.
32-bpp targets ignore the state. The program, its formula, its cost
and why it runs before blending: `shader/frontend/design.md` section 5,
"Dither". The ROP it is written for: `docs/hw/3d.md` "ROP: writing
colour". DITHERENABLE stays a raster-only state (a new key is a new program, which
marks the constants itself). Logged once: `3D: DITHERENABLE into a 16-bpp
target: the pixel programs dither`.

**Blended draws.** With SRCALPHA, INVSRCALPHA and BLENDOP ADD the program
multiplies by the alpha and carries the dither through the blend, and
the card gets ONE for the colour's source factor (`d3d/dblend.h`, the
formula in `shader/frontend/design.md` section 5). The alpha's factors stay
the game's, and so do those that transparency antialiasing decides by.

- **Program and factor change together.** A program of one form under the
  factor of the other draws a wrong picture. `prepare()` asks
  `dblend_form()` before it picks the programs and keeps the answer in
  `ff.rt_dblend`. The pixel key, `sh_parse_opts.ps_dblend` and `emit_rs()`
  all read it there, and a new answer marks `D3DDIRTY_RS`.
- **The switch** `BlendDither` 4 keeps the plain dither (README.md, "Registry
  switches").
- **Tests**: `test_dblend` (the table), `d3dtest dither` and `d3d8test`'s
  `blend dither:` lines (the layers, and draws that change the form every
  time), `d3dtest fsaa` (the layers at 4x).
- Logged once: `3D: a blended draw with DITHERENABLE into a 16-bpp target`.

### Colour keying

D3DRENDERSTATE_COLORKEYENABLE (DX5-7): with the state on and a source
colour key on stage 0's texture (the surface local's
DDRAWISURF_HASCKEYSRCBLT and ddckCKSrcBlt, from DDSD_CKSRCBLT or a later
SetColorKey: read at every keyed draw, nothing cached), the pixel key's
`ckey` makes the program discard texels within the key's range in all
four channels (`shader/frontend/design.md` "Colour keying"):
`d3dtex_ckey` decodes the key by the surface's masks into c[12..13]
(`texconv_ckey`: value / (2^bits - 1) minus / plus half a step, a missing
alpha always matching), and `prepare()` marks the pixel constants when
that range changes. Off, or an unkeyed texture, gives the programs
without it.

- Stage 0 only, compared on the filtered sample, COLORKEYBLENDENABLE
  not generated: `shader/frontend/design.md` section 6, decision 13.
  The HAL logs COLORKEYBLENDENABLE once and discards keyed texels as
  without it. It reports no D3DPTEXTURECAPS_COLORKEYBLEND.
- Keys on non-RGB textures (bump, DXT) are logged and ignored. A P8
  texture's key is an index: the key colour is its palette entry
  (section 18, "Paletted textures").
- Logged once when keying first happens (`3D: COLORKEYENABLE with a
  keyed texture`).
- Caps: D3DPTEXTURECAPS_TRANSPARENCY in the DX5-7 primitive caps, on
  `d3dtest ckey`'s CK and L3/L2 colour key lines. It is masked out of D3DCAPS8.

## 25. Caps

Caps follow passing tests (rule 1): a cap goes in only with a passing
conformance test (`tools/win98/d3dtest`, `d3d8test`, `ddtest`,
`gammatest`, `shader/tests`), and caps that needed a VM confirmation went
in with a commit of their own after it, so that commit can be dropped
alone. The caps live in `nv50hal.c` (DirectDraw) and `d3d/init.c` (DX7
`D3DHAL_GLOBALDRIVERDATA` and extended caps, DX8 `caps8`, the format
lists). The backing tests of the less obvious ones:

| Cap | Test |
| --- | --- |
| dwTextureBlendCaps DECAL, MODULATE, DECALALPHA, MODULATEALPHA, COPY, ADD (not the MASK values) | `d3dtest legacy`'s `L3`/`L2 TEXTUREMAPBLEND` lines |
| D3DPRASTERCAPS_DITHER (DX7 and DX8) | `d3dtest dither`'s `dither:` lines |
| D3DPTEXTURECAPS_TRANSPARENCY (DX5-7) | `d3dtest ckey` |
| MaxPointSize 64, D3DFVFCAPS_PSIZE | `d3d8test` `points:` |
| MaxAnisotropy 16, ANISOTROPY, MIN/MAGFANISOTROPIC | `d3d8test aniso`, `d3dtest aniso` |
| 4096x4096 textures, MaxTextureRepeat 8192 | `d3d8test limits` |
| READSCANLINE | `ddtest`'s flip check ("GetScanLine 0..h-1 seen") |
| multisample types 2, 4, 8 | `d3d8test fsaa` |
| volume textures, MaxVolumeExtent 512 | `d3d8test volume` |
| L6V5U5 | `d3dtest bump`, `d3d8test` texbem |
| P8 at the end of the DX5-7 list, ALPHAPALETTE, with `PalTextures` | `d3dtest pal`, `d3d8test p8`'s alpha palette |
| `D3DFMT_P8` at the end of `fmt8`, a texture only, and ALPHAPALETTE in D3DCAPS8, with `PalTextures` 2 only | `d3d8test p8` |
| DDCAPS2_PRIMARYGAMMA, D3DCAPS2_FULLSCREENGAMMA | `gammatest` |
| DDCAPS2_FLIPNOVSYNC, FLIPINTERVAL, DX8 intervals | `ddtest vsync`, `d3d8test present` |
| vs 1.1, ps 1.4 | `shader/tests` fixtures on the card, `d3d8test`'s shader scenes |

Not reported: vertex blending, A8P8, paletted cube maps and volumes, W-buffering, COLORKEYBLEND, range fog, edge antialiasing. Overlays are
not offered (DDOverlay reports none). GetScanLine on the VBE fallback
with a digital output reports the panel's lines while the head's timing
registers show a stale VGA timing (`docs/hw/display.md`), which nothing
can convert.

## 26. CPU-time paths and what to suspect

The HAL's per-frame CPU paths below are written for speed. Each is
covered by the regression runs (`ddtest`, `d3dtest`, `d3d8test`,
3DMark2001 SE). Together they gave 3DMark2001 SE 13 % (2026-11-09,
`history.md`). What each does, and the symptoms that point at it:

- **Handle lookups** (`d3d/context.c`, `d3d/hidx.h`): `(DirectDraw local,
  handle)` hashed to a chain of table entries (section 11). `lookup
  steps` in the profile is about 1 per lookup (about 1400 with a walk).
  Suspect it for: draws refused with "no vertices on a stream" / "no
  index buffer", textures or render targets not found.
- **Log output** (`nv50hal.c`): `REP OUTSB` per line. Suspect it for: a
  log with characters missing or doubled.
- **Indices** (`d3d/idx.h`, `dp2.c index_range` and `vertices_used`,
  `draw.c draw_elements` and `draw_indexed`): the index range and the
  VB_ELEMENT words 16 bytes at a time, and DX7 indexed tokens in packets of
  up to 2047 words instead of a header per pair (section 17). Suspect it
  for: spikes, missing triangles, wrong geometry in indexed draws.
- **Constant differences** (`pushbuf/g3d.c g3d_cb_update`, `draw.c
  cb_data`): only the words that differ from the HAL's copy of each
  constant buffer go out, and `constants` bytes per frame drop. Suspect it
  for: wrong lighting, colours, transforms, fog, the APS water (the
  constants a draw sees are the ones before it plus the changed words).
- **Constant rebuilds** (`draw.c d3d_set_rs` / `d3d_set_tss`, `tnl.c
  tnl_constants`): a render state set to the value it has, or one of the
  raster states no constant reads (Z, stencil, blending, alpha test, cull,
  fill, shade, colour mask), and the stage states other than the bump-env
  ones do not rebuild the constants. WORLD1..3 are not computed for
  programs that read no constant that far. Suspect it for the same
  symptoms as the constant differences, especially after a state change:
  fog, ambient, texture factor, point size, bump mapping.
- **Vertices** (`d3d/vtx.h`, `draw.c copy_streams`): a DX8 draw whose
  every stream lies inside a copy made earlier in the same DrawPrimitives2
  call uses it (`vertex reuses`), a draw that would bind exactly what is
  bound binds nothing (`binds kept`), no VERTEX_ARRAY_FLUSH without a CPU
  write, and copies with 16-byte stores. Suspect it for: vertices from the
  wrong object or frame, spikes.
- **Programs** (`draw.c get_prog`): the memo of section 22. Suspect it for
  a draw with the previous draw's program.
- **Flip runs ahead** (`flip.c`, "Running ahead", section 7). Suspect it
  for: tearing with vsync on, a frame shown late or not at all, a program
  that stops drawing and shows the frame before its last.
- **Lead bound** (`flip.c flip_lead`, `FLIP_LEAD` 2, `core/settings.c
  nv50_flip_lead`, section 7). Suspect it for: a lower score in a
  GPU-bound test (the GPU starving between frames would show as a
  `flip_lead` wait per Flip with the pushbuffer bytes per frame small), a
  hang at Flip (`fence not reached` names PW_FLIP_LEAD's wait).

## 27. Costs that stay, and why

- **No VRAM copy per DX8 vertex or index buffer.** The DX8 runtime keeps
  these buffers in its own system memory and the HAL is never told of a
  Lock or Unlock of them (`docs/ddi/runtime.md` section 6). Without
  that, a copy kept across calls cannot know what changed, and
  comparing the bytes costs as much as copying them. Getting there needs
  the D3DBuffer (DDHAL_DDEXEBUFCALLBACKS) callbacks, with the HAL owning
  the buffers' memory and seeing every lock with its DISCARD/NOOVERWRITE
  flags (`docs/ddi/questions-settled.md` 19 and 21, `hal32/design.md` section 17): a DDI change to be traced in the VM first.
  Inside one call the copies are reused (section 26).
- **The REF_CNT at the end of every kick** (`blt.c submit`, `pb_ref`).
  The puller waits for the engine to go idle before it sets the counter,
  so every kick drains the GPU (a bubble per DrawPrimitives2 call, 258
  kicks a frame in one 3DMark2001 test). Mesa and nouveau fence with a
  release instead (`nv50_screen_fence_emit`: QUERY_GET at the end of the
  3D pipeline, and the kernel's nv84_fence, a PFIFO semaphore) and do not
  stall the puller. Here every CPU access to GPU-written memory rests on
  REF meaning "all of the channel's earlier work is done": Lock after a
  resolve (a 2D-engine copy), the vertex ring's reuse, texture copies,
  `flip_write`. Both nv50.drv and the hang report read REF too. Whether a 3D
  QUERY_GET is written only after the 2D-engine copies before it have
  landed is not measured on this card, so REF stays.
- **The pushbuffer is 256 KB** (`blt.c HAL_PB_SIZE`). The `pb` waits (up
  to 17 a frame in 3DMark2001's Lobby) are the CPU waiting for the GPU to
  fetch. With the constants sent as differences there is less to fetch.
  The channel is made once per boot, so a new size needs a reboot. It is
  not changed without a measurement.
- **Render-target shadows** are copied to the linear surface on every
  Flip, Lock and Blt, and DXT rows under 64 bytes and system-to-video
  blits go through the CPU.

## 28. PsDebug: bisecting a ps 1.4 shader

`HKLM\Software\W98NV50\nv50`, DWORD value `PsDebug` (absent = 0), read
at every ContextCreate (so: set it, then start the application, and the log
says `PsDebug <value> (was ...)` when it changes). Bits 0-9 apply to
applications' ps 1.4 programs only, and everything else draws as always. It
was made for 3DMark2001 SE's Advanced Pixel Shader water
(`docs/hw/3d.md`, the texture-register group rule), but the output
modes work on any ps 1.4 shader.

| Bits | Value | Effect |
| --- | --- | --- |
| 0-3 | 0 | normal output |
| | 1 / 2 / 3 / 7 | r1 / r2 / r3 / r4 as the program leaves them (the water: reflection fetch, refraction fetch, the lrp weight r3 * r4, the r4 fetch) |
| | 4 | r1.xy at the phase marker (the water: the bumped reflection coordinates) in red / green, blue 0 |
| | 5 | r0.xy at the phase marker (the water: the bump map's du, dv) as 0.5 + 0.5 x, blue 0.5 |
| | 6 | r0 before the shader's last instruction (the water: the lrp, before `mul r0, r0, c0`) |
| | 8 | c0 (as the shader reads it, clamped to [-1, 1]) |
| 4 | 0x10 | texture register blocks placed anywhere, unaligned (the water: $r1 $r11 $r7 $r15 $r19), instead of on a multiple of 4 |
| 5 | 0x20 | the program waits for each texture fetch right after issuing it (no two fetches in flight) |
| 6 | 0x40 | every implicit-LOD fetch as `texlod` with LOD 0 (no derivatives, no LOD) |
| 8 | 0x100 | the samplers of the draw: point filtering, no anisotropy, mip filter none, LOD clamped to 0 |
| 9 | 0x200 | the samplers of the draw: CLAMP_TO_EDGE on u, v and w |
| 10 | 0x400 | every point draw (any program): `POINT_RASTER_RULES` D3D instead of OGL (section 23) |

Output modes (alpha 1) keep the shader's own result in the program,
multiplied by 0 and added (MUL_ZERO_WINS makes that exactly +0), so the
program still makes every fetch in the same order with its blocks in the
same registers (mode 5 excepted: r0.xy stays live, the phase-2 blocks
move). What the program computes from a fetch result read too early
(modes 3 and 6) shows as computed, while a fetch result itself (modes 1, 2, 7)
is read at the end, when it has long arrived. Bits 0-6 go to the compiler
(`shader.h` `SH_DEBUG_*`) and are part of the program cache key. The log
names the value each application program was compiled with and where a
ps 1.4 program's fetches landed (`texture blocks at $r4 $r12 ...`).
`shader/tests/test_aps.c` checks the compiler bits on the water through
the interpreter and the simulator.

Setting it in the guest: a file `psdebug.reg` with

    REGEDIT4

    [HKEY_LOCAL_MACHINE\Software\W98NV50\nv50]
    "PsDebug"=dword:00000010

and `regedit /s psdebug.reg` (dword:00000000 to switch it off).

## 29. Profile: where the HAL's time goes

`HKLM\Software\W98NV50\nv50`, DWORD value `Profile` (absent = 0 = off),
read at every ContextCreate like PsDebug. Non-zero switches the profile
on (a value of 500 or more is the summary interval in ms, else 2000).
The log says `profile on: rdtsc N MHz against QueryPerformanceCounter`
(rdtsc is calibrated once, 50 ms against QPC, when it goes on). Off,
every probe is a load and a branch, while on it is an rdtsc and a few adds into the
shared accumulators, nothing logged in the hot path (`prof.h`, `prof.c`).
The accumulators are shared data, and only the lock's owner touches the
stack of open categories. A pop finds its category on the stack, so an
early return that skips a pop costs accuracy, never the stack.

    REGEDIT4

    [HKEY_LOCAL_MACHINE\Software\W98NV50\nv50]
    "Profile"=dword:00000001

Every interval with drawing or flips, at the first HAL exit after it, a
block of five lines `prof #N ...`, and at ContextDestroy the same block for
the whole context (`prof ctx N total`: 3DMark2001 makes a context per
test, so that is one test's total). Per frame (`/fr`, frames = flips
taken) or, without flips, per second:

    prof #3 2.0 s: 412 frames (205.9 fps), dp2 3.0/fr, draws 120.0/fr (refused 0.0); in the HAL 2512.3 us/fr of 4856.1 (51.7 %), waiting 830.2 us/fr; clocks core 399 shader 810 memory 399 MHz
    prof #3 us/fr: walk 60.1 scan 3.2 lookup 25.0 prep 210.4 prog 12.3 tex 80.2 rs 30.1 const 250.7 vtx 700.3 idx 90.4 emit 20.1 submit 15.2 shadow 4.1 flip 40.2 vxd 30.3 log 0.1 | wait 830.2 | entries (calls x us) dp2 3.0x560.1 clear 1.0x20.3 flip 1.0x870.4 other 2.0x5.1
    prof #3 waits/fr: flip_gpu 1.0x800.1us (passed 0.0) ring 0.1x290.0us (passed 0.9) pb 0.0x0.0us (passed 0.0)
    prof #3 counts/fr: kicks 5.0 fence reads 12.0 tex flushes 1.0 tex binds 130.0 tex binds emitted 40.0 program binds 20.0 rs 60.0 viewports 2.0 vs const 120.0 ps const 120.0 stream binds 120.0 lookups 240.0 lookup steps 9000.0 vxd 3.0 resolves 1.0
    prof #3 bytes/fr: vertices 2400000.0 indices 60000.0 constants 500000.0 pushbuffer 700000.0 index scan 30000.0 gpu copies 3145728.0; vxd calls (x us): status 2.0x8.1 base 1.0x9.2

(numbers invented to show the format). Line 1: the interval, frames and
fps, DrawPrimitives2 calls and draws, the time inside HAL entry points
against the wall time (the rest is the application, the runtime and
everything else), the time spent waiting, the clocks (CLOCKS_GET). Line
2: exclusive time per category (`prof.h` PC_*, which add up to the time in
the HAL), then the entry points with calls x average inclusive us.
`walk` is DrawPrimitives2's own token walk and state tokens, `scan` the
pass that finds the vertices a DX7 call uses, `lookup` surface handle
lookups, `prep` draw validation (keys, lights), `prog` program lookups
and binds, `tex` texture binds and uploads, `rs` render state and
viewport methods, `const` constant uploads, `vtx` vertex copies into the
ring and stream binds, `idx` index range scans and inline indices,
`emit` the draw methods, `submit` the kicks, `shadow` render target
copies, `cpucopy` CPU copies (Blt from system memory, TEXBLT,
BUFFERBLT). Line 3: each wait site (`prof.h` PW_*, `PW_HALLOCK` and
`PW_FLIP_LEAD` among them) as times waited x average us, and the times
the site found nothing to wait for, and `Flip held by WASSTILLDRAWING` is the
time from a refused Flip to the one taken (the runtime's spin, outside
the HAL). Line 4: counts (`prof.h` PK_*): kicks (each ends with a
REF_CNT, which makes the FIFO wait for the engine to go idle), fence
reads (uncached control page reads, about 1.3 us each under VFIO),
texture cache flushes (each with GRAPH_SERIALIZE), the state the draws
emitted again (`vs const`/`ps const` are the constant sets built,
`vertex reuses` the DX8 draws that took an earlier copy of their call,
`binds kept` the stream bindings not emitted again, `lookup steps` the
hash chain entries compared, `P8 conversions` the P8 texture levels
converted with their palette, section 18). Line 5: bytes: vertices the CPU copied into
the ring (VRAM through BAR1), indices and constants pushed inline
(constants: only the words that changed), the whole pushbuffer, CPU
copies, indices read on the CPU, 2D-engine copies, followed by the VxD calls by code.
