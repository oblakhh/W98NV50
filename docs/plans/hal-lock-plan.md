# Item 11: a lock around the HAL entry points

Plan, 2026-11-14 (stabilisation item 11). **Implemented on 2026-11-14**:
the steps and their commits are in section 12, what the implementation
found and changed in section 11; sections 0-10 are the plan as written,
and where they disagree with section 11, section 11 holds. Facts carry
their evidence; what is not established is marked **unverified**. Measurements of 2026-11-14 are from
the Win98 SE VM (KERNEL32 4.10.2222, DirectX 9.0c runtime), debugcon
log, with a temporary instrumented nv50hal.dll that is not in the
repository.

## 0. Summary

- One global, recursive lock in nv50hal.dll's shared data, taken in
  `hal_enter` and released in `hal_leave` (every callback already runs
  between the two), also by `DriverInit` and `DllMain`. The lock word is
  the owner's thread id, taken with a locked compare-exchange; a waiter
  polls with `Sleep`.
- A waiter is loud after 3 s (holder pid, tid, entry point, time held)
  and every 3 s after that. It takes the lock over at once when the
  owner's process is gone, and after 10 s from a live owner. A takeover
  runs one recovery routine (unkicked pushbuffer words dropped, 2D/3D
  state emitted again, per-call state reset).
- The runtime already serialises most entry points with the Win16 lock
  (measured, §2). The HAL lock closes what that leaves open: the entries
  that arrive without it (CreateSurfaceEx, GetDriverInfo, the DLL
  detach), and the state a process leaves behind when it dies inside.
- State-block recording stops being global: each context records its
  own block; a block that is not at the arena top when it grows is moved
  there (§6).
- Cost: 15 ns per uncontended acquire and release (measured, §5.6).

## 1. What the code does today

- nv50hal.dll is linked at 0xB0100000 with every section shared
  (`hal32/Makefile`: `w9xfix.py shared`, `check-shared`), so every global
  and every function-level `static` exists once for all processes.
- Every callback is a wrapper `X32` that calls `hal_enter("X", save)`,
  the body, `hal_leave(save)` (`hal32/vxd.c`; 26 wrappers, list in §3).
  `hal_enter` does not exclude anybody: it records `in_pid`/`in_what`,
  logs "`X` (pid a) entered while `Y` (pid b) is inside for n ms" when
  `in_pid` is another process, drops a dead process's unkicked words
  (`hal_drop_dead_batch`: `last_enter`, `chan_unkicked`,
  `hal_process_alive`, `chan_drop_dead`), polls the pending flip
  (`flip_poll`) and feeds the profile.
- `DriverInit` (zeroes the HAL area of nv50.drv's block, `chan_init`) and
  `DllMain` (the `attached[]` table, `d3dhw_fini` on the last detach
  behind the interlocked `finishing` flag, `vxd_close`) run outside
  `hal_enter`.
- No HAL code sleeps: every wait is a busy loop on `GetTickCount` with a
  limit (fences and pushbuffer space 2 s, then the channel is given up;
  flip takes and vertical blank 100 ms; `hal32/blt.c`, `flip.c`).
- No entry point calls another entry point (no `X32` is called from
  inside `hal32/`). The only call out of the HAL into the runtime is the
  parse-unknown-command callback inside DrawPrimitives2
  (`d3d_parse_unknown`, `hal32/d3d/dp2.c`).
- An entry point kicks what it wrote before it returns
  (`d3d_draw_flush`, `submit`): unkicked words at an entry mean the last
  one inside did not finish.
- `hal_log` is safe from any number of threads (interlocked slots,
  `hal32/nv50hal.c log_in`). `vxd()` (`hal32/vxd.c`), which `hal_log`
  reaches for the ring path and for a process's first line, writes the
  handle table `procs[]` without any exclusion.
- `hal32/hal.h` says in its header comment that DirectDraw serialises
  the calls with its own cross-process lock; `docs/ddi/runtime.md` §5
  said nothing serialises them. Both were half right (§2).

## 2. What the runtime does (measured 2026-11-14)

Method: `hal_enter` counted, per entry point, whether the calling thread
owns the Win16 lock. KERNEL32 ordinal 96 (`_ConfirmWin16Lock`, no
arguments, returns the lock's recursion count when the calling thread
owns it, else 0) was inlined from its disassembly at 0xBFFB3778
(`cmp [0xBFFC9CEC],1` / `mov ecx,[0xBFFC9470]` / owner at +8 against the
current thread / count at +4). Runs: `ddtest`, `ddtest desktop`,
`d3d8test`, `d3dtest`, each 0 failures on the instrumented build.

| Entry point | With the Win16 lock | Without |
| --- | --- | --- |
| Blt, Flip, GetBltStatus, GetScanLine, WaitForVerticalBlank, Lock (count up to 3), CanCreateSurface, CreateSurface (count up to 2), DestroySurface (DDHELP's too), GetAvailDriverMemory, ContextCreate, ContextDestroy, DestroyDDLocal | every call | 0 |
| DrawPrimitives2 (DX7 and DX8 contexts) | every call (8192 and more) | 0 |
| GetDriverInfo | 88 | 64 (d3d8test's process) |
| CreateSurfaceEx | 136 | more than 4096 (d3d8test's process; also a DX7 child of `ddtest reclaim`) |
| GetFlipStatus, Clear, Clear2, ValidateTextureStageState, SetRenderTarget, ContextDestroyAll, GetDriverState, DriverInit, DllMain | not called in these runs, or not counted | **unverified** |

Consequences:

- On Win98 the runtime's cross-process serialisation is the Win16 lock.
  Two entries that both arrive with it cannot overlap. An overlap needs
  at least one entry that arrives without it: CreateSurfaceEx and
  GetDriverInfo from Direct3D 8 (and DX7 texture creation), the DLL
  detach, and whatever the runs above did not exercise (3DMark2001,
  games, multithreaded devices: **unverified**).
- CreateSurfaceEx is the dangerous one: it writes the handle table and
  its hash index and copies surface locals (`remember`,
  `hal32/d3d/context.c`) while another process's DrawPrimitives2 looks
  handles up, if that thread is preempted inside the HAL.
- A waiter on the HAL lock will usually hold the Win16 lock while it
  waits. The holder must never need it (§5.3).
- **The observation behind item 11 was not two live processes.** "DestroySurface
  entered while DrawPrimitives2 is inside for 11 ms" is in two logs of
  2026-11-07 (`debugcon-hang-fillrate-2.log` of the 3DMark2001 runs, not in
  the repository, line 4709, `debugcon-hang-two-processes.log` line 12272), each time
  directly after the 280-character `DX8 DRAWINDEXEDPRIMITIVE ... first
  vertex` log line, as the last lines before the hang; the two clean
  3DMark2001 logs of that day have none. That log line is the one that
  overflowed `wvsprintf`'s 256-byte buffer (runtime.md §10): 3DMark2001
  died inside DrawPrimitives2, `in_pid` stayed set, and the other pid is
  the cleanup. The six lines of 2026-11-10
  (the Motorhead freeze's debugcon log, not in the repository, 16324-16334)
  are the same: DDHELP cleaning up after Motorhead died inside
  ContextCreate.
- A live overlap was not seen: `d3d8test` and four `ddtest desktop` runs
  at the same time gave 45 changes of process between entries and 0
  "entered while" lines (2026-11-14; the tests themselves failed with
  DDERR_SURFACELOST, the full-screen test taking the surfaces of the
  other). The window exists (table above); it has to be forced to be
  tested (§7).

## 3. Entry-point inventory

"W16": arrives with the Win16 lock (§2): yes, no, mixed, ? (not measured).

| Entry point | Reached through | W16 | Shared state it touches |
| --- | --- | --- | --- |
| `DriverInit` | export, each load of the DLL by the runtime | ? | the HAL area in nv50.drv's block (callback tables, DDHALINFO, mode list), `chan_init` (channel, `struct pb`, `st_valid`, `fb_gpu`, the video-memory budget), `gdd`/`cb1`/`texfmt` (d3d/init.c), `hal_gamma` |
| `DllMain` attach/detach | the loader | ? | `attached[]`, `untracked`; on the last detach `d3dhw_fini` (kicks on the channel, frees the 3D buffers); `vxd_close` (`procs[]`) |
| `GetDriverInfo` | DDHALINFO | mixed | `parsers[]`, the caps builders' statics, `hal_gamma`, settings |
| `CanCreateSurface` | DDHAL_DDCALLBACKS | yes | reads formats and settings |
| `CreateSurface` | DDHAL_DDCALLBACKS | yes | `surfs[]`, `vid_used`, `vid_gpu_used`, VxD buffer objects, the flip chain state, shadows |
| `WaitForVerticalBlank`, `GetScanLine` | DDHAL_DDCALLBACKS | yes | the flip statistics; the VxD's scanout status |
| `DestroySurface` | DDHAL_DDSURFACECALLBACKS | yes | `surfs[]`, the handle table (`d3d_surface_destroyed`), `tex[]`, the bound 3D state (`d3dhw_forget`), the channel (fence wait), the flip chain |
| `Lock` | DDHAL_DDSURFACECALLBACKS | yes | `surfs[]` (shadow and Z resolves emit and kick), the channel, flip state, the GDI fence mirror |
| `Blt` | DDHAL_DDSURFACECALLBACKS | yes | the 2D state (`st_*`), the channel, `surfs[]`, shadows, the texture cache flag |
| `GetBltStatus` | DDHAL_DDSURFACECALLBACKS | yes | a surface's `last_seq`, the channel's REF |
| `Flip`, `GetFlipStatus` | DDHAL_DDSURFACECALLBACKS | yes / ? | all of `flip_*`, `scan_base`, the channel, settings |
| `GetAvailDriverMemory` | GUID_MiscellaneousCallbacks | yes | `vid_used` |
| `ContextCreate`, `ContextDestroy` | D3DHAL_CALLBACKS | yes | `ctxs[]`, `next_id`, vertex declarations, state blocks, shaders (`d3d_decl_forget`), the profile, `d3d_ps_debug` |
| `ContextDestroyAll` | D3DHAL_CALLBACKS (DDHELP) | ? | the same for every context of a pid |
| `DrawPrimitives2` | D3DHAL_CALLBACKS3 | yes | everything: the context, the per-call draw state (`call`, `vcache`, `call_um`), the program cache, constant-buffer shadows, `tex[]` and TIC/TSC tables, handle lookups, the state-block arena, `decl8[]`, the shader arena, the bound 3D state, the vertex ring, the channel |
| `Clear2`, `Clear`, `SetRenderTarget`, `ValidateTextureStageState` | D3DHAL_CALLBACKS2/3 | ? | the context, the bound 3D state, the channel |
| `CreateSurfaceEx` | GUID_Miscellaneous2Callbacks | mixed | the handle table, its hash index, `d3d_handle_gen`, surface copies in the calling process's heap, `tex[]` |
| `DestroyDDLocal` | GUID_Miscellaneous2Callbacks | yes | the handle table, the hash index |
| `GetDriverState` | GUID_Miscellaneous2Callbacks | ? | none (answers UNSUPPORTED) |

Not registered, so never called: Unlock, SetColorKey, AddAttachedSurface,
the overlay, palette and execute-buffer callbacks, FlipToGDISurface
(`hal32/nv50hal.c DriverInit`). An application writes a locked surface
after `Lock` has returned, outside the HAL: no HAL lock can cover that.

## 4. What is shared and what must be serialised

Everything in §3's last column, in three groups that one entry point
often touches together:

1. **The DirectDraw channel**: `struct pb` in nv50.drv's block
   (`blk->halPb`: `cur`, `seg_start`, `ib_put`, `ib_kicked`, the fence
   counter), `blk->halLastSeq`, `halBroken`. Two writers interleave
   method words and kick each other's half-written methods. The cached
   2D state (`st_*`), the bound 3D state (d3d/hw.c), the constant-buffer
   shadows and the texture bind cache describe what the stream has set:
   they belong to the same critical section as the words.
2. **Tables and arenas**: `surfs[]` and the two budgets, the handle table
   and hash index, `ctxs[]`, `tex[]`, the program cache and code
   segments, `decl8[]`, the shader arena, the state-block arena, the
   vertex ring's segments, `procs[]`, `attached[]`, `parsers[]`.
3. **Per-call scratch that is global only because the data is shared**:
   `call`, `vcache`, `call_um`, `flip_entry`, the profile's stack
   (`prof.c st[]`, `depth`), the log budgets and counters.

Read without the lock, by design: the channel's REF and the GDI
channel's REF and fence mirror (volatile reads of hardware and of
nv50.drv's block), the log path. The lock does not order the HAL against
nv50.drv's GDI channel; that open point is unchanged.

## 5. The lock

### 5.1 Primitive: an interlocked owner word in the shared data

```c
/* hal32/lock.h */
struct hal_lock {
    volatile LONG owner;        /* thread id of the owner, 0: free. The only word taken with a locked cmpxchg */
    volatile DWORD pid;         /* owner's process id; 0 between taking `owner` and writing it, and before release */
    DWORD depth;                /* nesting of the owner, >= 1 while owned */
    DWORD outer_sp;             /* address of the outermost entry's `save` (the abandon rule, 5.4) */
    const char *what;           /* the outermost entry point */
    DWORD t0;                   /* GetTickCount when taken */
    volatile LONG waiters;
    DWORD n_taken, n_waited, max_wait_ms, n_dead, n_stolen, n_abandoned;   /* written by the owner only */
};
```

Acquire (outermost): `cmpxchg(&owner, 0, tid)`; then `pid`, `what`, `t0`,
`depth = 1`, `outer_sp`. Release: `pid = 0`, then `owner = 0` (a plain
store of the last word; x86 stores are atomic and ordered). `pid` is
cleared first and written last so that a waiter never pairs a new owner
with the previous owner's pid.

Thread ids are system-wide on Win9x: `GetCurrentThreadId` returns the
thread's kernel object address xored with a constant (disassembly at
0xBFF813EC; the ids logged are of the same family as the pids, e.g. tid
fffd415d in pid ffffc139, 2026-11-14). Recursion is recognised by
`owner == tid && pid == GetCurrentProcessId()`.

Why not the others:

- **A named Win32 mutex**: handles are per process, so it needs a handle
  table like `procs[]` and an `OpenMutex`/`CreateMutex` on a process's
  first entry; every entry costs two ring transitions
  (`WaitForSingleObject`, `ReleaseMutex`); `WAIT_ABANDONED` covers a dead
  thread, which is its one advantage. Whether `CreateMutexA` and
  `WaitForSingleObject` stay clear of the Win16 lock is **unverified**.
- **A critical section in shared memory** (what DirectDraw itself uses
  elsewhere): `EnterCriticalSection` has no timeout and
  `TryEnterCriticalSection` is a stub on Win9x, so rule 7 cannot be met.
- **A mutex in the VxD**: two `DeviceIoControl` calls per entry. A VxD
  call costs microseconds (the profile's `PC_VXD`; a fence read alone is
  1.3 us), against 15 ns here; and a thread blocked in ring 0 with the
  Win16 lock held is harder to make loud.

### 5.2 Waiting, the timeout, the loud line

```
t0 = now; next_log = 3000
loop:
    if cmpxchg(&owner, 0, tid) == 0: taken
    o = owner; p = pid; if o != owner: continue        (a consistent pair)
    every 64 ms, and at the first failure:
        if p != 0 and !hal_process_alive(p):
            if cmpxchg(&owner, o, tid) == o: taken, recover(DEAD)
    waited = now - t0
    if waited >= next_log: log the loud line; next_log += 3000
    if waited >= 10000:
        if cmpxchg(&owner, o, tid) == o: taken, recover(STOLEN)
    Sleep(tries < 4 ? 0 : 1)
```

The loud line (through `hal_log`, which needs no lock), before anything
else happens:

    nv50hal: lock: Blt (pid fffd6f53 tid fffd40a1) waits 3000 ms for DrawPrimitives2 (pid fffd3b0b tid fffd415d, depth 1), held for 3011 ms; owner process alive; unkicked words 212

- 3 s: no legitimate entry holds longer than its own give-up waits (2 s
  for a fence or pushbuffer space, then the channel is off and later
  waits return at once).
- 10 s, live owner: the waiter takes the lock (`n_stolen`, logged as a
  second loud line naming both sides). The old owner, if it ever runs
  on, finds `owner != tid` in `hal_leave`, logs it and releases nothing.
  The system then is where it is today (two inside), never worse, and
  the line says so. This also ends a deadlock with the Win16 lock (5.3)
  instead of hanging Windows.
- Windows 98 runs one CPU: a waiter cannot gain anything by spinning, so
  it yields at once. `Sleep` is VxDCall 0x2A0009 (VWIN32), no 16-bit
  thunk (disassembly at 0xBFF92D08), and legal with the Win16 lock held.
  `Sleep(1)` after four `Sleep(0)` lets a lower-priority owner run.
- Fairness: none (whoever polls first after a release wins). It matters
  little: contention needs an entry without the Win16 lock (§2). The
  lock keeps `max_wait_ms` and `n_waited`; they are logged with the
  profile summary and at the last detach. If a test shows a waiter
  starved (waits above 100 ms with a live, progressing owner), the fix
  is for `hal_leave` to `Sleep(0)` once after a release when `waiters`
  is not 0 and the same thread has taken the lock 64 times in a row.

### 5.3 The Win16 lock

- The HAL lock is a leaf: its holder waits for nothing but the GPU
  (bounded), the VxD (`DeviceIoControl`), VMM (`VirtualQuery`, the
  registry), its own process heap (`hal32/crt.c`) and the runtime's
  parser callback. It never takes a runtime lock.
- The rule "nothing in a callback may take the Win16 lock" (runtime.md
  §10) becomes a deadlock rule. Today a callback that thunked to 16-bit
  KERNEL would wait until the Win16 owner left. With the HAL lock, the
  Win16 owner may be the waiter: A (CreateSurfaceEx, no Win16 lock) holds
  the HAL lock and asks for the Win16 lock, B holds the Win16 lock and
  waits for the HAL lock. The 10 s takeover breaks it, loudly.
- The calls the lock itself adds are clean: `GetCurrentThreadId`
  (two instructions and a call inside KERNEL32), `Sleep` (VxDCall),
  `OpenProcess`/`GetExitCodeProcess`/`CloseHandle` (KERNEL32-internal,
  no `mov cl, n` thunk at their heads; in use inside `hal_enter` since
  2026-11-10 through `hal_process_alive`).
- A waiter that holds the Win16 lock stops all 16-bit code (GDI, USER)
  for as long as it waits. That is bounded by the holder's entry (and by
  10 s), and it is what the runtime does to the system during any long
  callback already.

### 5.4 Recursion and abandoned ownership

- Recursion is not needed by today's code (no entry calls an entry; the
  parser callback only parses). It is kept because the runtime may call
  back in a way not seen yet and because of faults: `depth++` when
  `owner == tid` and the new `save` lies below `outer_sp`; `hal_leave`
  decrements and releases at 0. `flip_poll` and the dead-batch check run
  only at depth 1, as `!save[0]` does today.
- **The abandon rule.** A callback that faults never reaches `hal_leave`.
  If the runtime swallows the fault, the thread lives and still owns the
  lock. When that thread enters again, its new `save` is at or above
  `outer_sp` (the old frame is unwound; a true nested entry is always
  deeper in the stack): the entry logs
  `lock: pid/tid left <entry> without leaving (a fault the runtime caught?)`,
  runs recover(ABANDONED) and starts again at depth 1. An entry made by
  the runtime's exception handler during the dispatch is below the
  faulting frame and counts as nested, which is right. Other threads
  and processes get the lock by the 10 s takeover.
- **Item 12** (SEH around the callback bodies) calls
  `hal_leave_fault(save)` from its handler: recover(FAULT) and release
  at once, so nobody waits 10 s. The lock is ready for it; item 12 only
  adds the frame.
- **A process that dies inside**: the next waiter sees
  `!hal_process_alive(pid)` at its first failed try or within 64 ms and
  takes over with recover(DEAD). DDHELP's cleanup arrives within 8 ms of
  such a death (runtime.md §10) and is the usual first waiter. A pid
  reused by a new process before anybody looked makes the dead owner
  look alive: then the 10 s takeover applies.
- **A thread killed inside while its process lives** (`TerminateThread`,
  or the last thread of an `ExitProcess` reaching `DllMain`): Win98 has
  no `OpenThread`, so only the 10 s takeover sees it; except in
  `DLL_PROCESS_DETACH` with `lpReserved != NULL` (process termination:
  every other thread of the process is gone), which takes over at once
  when `pid` is its own.

### 5.5 Recovery

One routine, `hal_recover(why, old_pid, old_what)`, called with the lock
held, replaces the `last_enter` heuristic of `hal_drop_dead_batch`:

1. `chan_drop_dead`: `pb_drop_unkicked`, `st_valid = FALSE`,
   `d3dhw_state_lost` (as today).
2. Per-call scratch: `flip_entry = FALSE`, the profile's stack emptied
   (`depth = 0`), `d3d_vtx_forget`, `call_um = NULL`, every context's
   `dirty = D3DDIRTY_ALL`.
3. One log line with why, who, the entry point, how long it was held and
   the words dropped.

Not repaired: a table the dead owner was halfway through (a handle
table entry linked into the hash index but not filled, a SURFREC with a
buffer object and no size). The line names the entry point, which names
the table. Reclaiming a dead process's records is the separate open
point "Records of a process nobody cleans up after".

`DriverInit` also drops unkicked words when it takes over a channel made
by an earlier load of the DLL (`chan_init`, `blk->halChan` set): the lock
and `last_enter` live in the DLL's data and are fresh after a reload,
the channel is not.

### 5.6 Cost

- Measured in the VM (i5-3470 host, KVM), 2026-11-14: 1 000 000 x
  (`GetCurrentThreadId` + locked compare-exchange + store + release) take
  18 378 ticks of the 1 193 180 Hz counter: **15.4 ns** each.
  `GetCurrentProcessId`, which `hal_enter` already calls, is 6.0 ns
  (7 155 ticks per million).
- Estimate per entry with the bookkeeping stores: 20 to 30 ns. A frame
  with 2 000 entries pays 0.05 ms; at 100 frames a second that is 0.5 %.
  3DMark2001's heaviest test kicks 258 times a frame (compat.md), so the
  real number is lower. Polling loops (4 million Flip calls and 2
  million GetBltStatus calls in the test runs) pay it per poll and are
  waiting anyway.
- How to show it (step 9): the HAL's profile (`Profile` = 1) gains a wait
  site `PW_HALLOCK` and prints calls and lock stats per interval;
  `LockOff` = 1 (below) gives the A/B on one build; 3DMark2001 SE default
  run, three times each way, back to back on a quiet host (scores move 5
  to 12 % with host load: the expected cost is inside the noise, so the
  profile's per-entry CPU time is the number, the score the sanity
  check); Motorhead's Z lock (the run of 2026-11-13, not in the repository,
  as the reference); `ddtest rate` and `d3d8test present`.

### 5.7 Debug switches (registry, `HKLM\Software\nvlegacy\nv50`, DWORD)

Read at `DriverInit` and at every `ContextCreate` (as `PsDebug` is), so
they change without a reboot; absent = 0.

- `LockOff` = 1: `hal_enter` takes no lock and keeps today's detector
  (`in_pid`, the "entered while" line). For the A/B and to show the race.
- `LockHoldMs` = n: every outermost CreateSurfaceEx stays inside for n
  ms after entering (`Sleep(1)` in a loop). It widens the one window
  that is known to be open (§2) so that a test hits it every time.
- `LockTest` bit 0: the next CreateSurfaceEx returns without
  `hal_leave`, once (a swallowed fault, for the abandon rule and the 10 s
  takeover); the bit is consumed in the HAL's copy, not in the registry.

## 6. Granularity: one lock

- Contention is rare by construction (§2): there is nothing to win by
  letting a Blt of one process run beside a DrawPrimitives2 of another.
- The groups of §4 are entangled: DrawPrimitives2, Lock, Blt,
  DestroySurface and CreateSurface each touch the channel and tables.
  Two locks would be taken together almost everywhere, and add an order
  to get wrong.
- One lock makes "who is inside" one fact, which the loud line, the
  takeover and item 12 need.
- The lock struct is self-contained. If the GDI-against-HAL ordering is
  ever taken up, it can move into nv50.drv's block unchanged in layout;
  nothing here depends on that.

## 7. State blocks across processes

Today (`hal32/d3d/dp2.c`): one global `sb_recording`; a recording sits
at the arena top and spans DrawPrimitives2 calls (BEGIN in one call, END
in a later one). So:

- a second context's BEGIN while another records is refused
  ("BEGIN while another context records; ignored") and its tokens
  execute instead of being recorded;
- a process that dies while recording leaves `sb_recording` set until
  DDHELP's ContextDestroyAll reaches `sb_forget`;
- `sb_compact` (called when a recording finds the arena full) moves
  blocks while, without a lock, another process's EXECUTE or CAPTURE
  could be walking one.

The lock fixes the third (EXECUTE, CAPTURE and compaction are inside
entry points). It cannot fix the first two: a recording outlives the
entry. Change the recording to be per context:

- Drop `sb_recording`. `ctx->sb_rec` (already per context) is the only
  record of who records what; BEGIN is refused only when that context
  records already.
- `sb_record` appends to block `i`. If `sb[i].off + sb[i].len != sb_top`
  (another context's block or recording came after it), the block is
  first moved to the top: when `sb_top + sb[i].len + n` does not fit,
  compact (which keeps `sb[i]` valid: it works by entry index), then
  `MoveMemory(sb_arena + sb_top, sb_arena + sb[i].off, sb[i].len)`,
  `sb[i].off = sb_top`, `sb_top += sb[i].len`. The old place is a gap
  the next compaction closes. Then append as today.
- `sb_delete`, `sb_forget`, END: only `ctx->sb_rec` is cleared.
- Cost: nothing while one context records; one copy of the block per
  switch between interleaved recordings.
- The arena functions move into `hal32/d3d/sb.h` (as `hidx.h`, `idx.h`
  and `vtx.h` are headers with host tests) with
  `hal32/tests/test_sb.c`: two recordings interleaved token by token
  equal the two recorded one after the other; compaction during an
  interleaved recording; a full arena marks only the growing block
  broken; delete and forget of a recording block.

## 8. Tests in the VM

### 8.1 A new guest tool: `tools/win98/haltest`

CRT-free MinGW like the others, lines through `common/tlog.h`
(`haltest: ok ...` / `haltest: FAIL ...`, last line
`haltest: done: N failure(s)`), added to `docs/testing.md` §3.2 and
`docs/tools.md`. The parent starts children of itself
(`CreateProcessA`, as `ddtest reclaim` does), synchronises them with
named events and sums their exit codes. All children are windowed
(DDSCL_NORMAL, `Windowed = TRUE`) so that none takes the others'
surfaces. Roles:

| Role | What it loops | Its own check |
| --- | --- | --- |
| `dd` | create an offscreen surface, colour-fill, Blt to a second one, Lock and read back, Release | every pixel read is the fill colour |
| `tex7` | DX7: create a mipmapped texture, Lock and fill, Release (CreateSurfaceEx without the Win16 lock, §2) | creation succeeds, `GetAvailableVidMem` returns to its start value at the end |
| `d3d8` | D3D8 windowed device: create and release textures, draw a quad textured with the newest one (its colour encodes the loop count), copy the back buffer and read the centre | the pixel is the texture's colour |
| `sb8` | D3D8: BeginStateBlock, set TEXTUREFACTOR to a per-process colour and the stage to select it, wait for the partner's event, EndStateBlock; then set another colour, Apply, draw, read back | the pixel is the block's colour, in both processes |
| `kill` | the `tex7` loop, announcing each iteration on the log | none: it is killed |

Subcommands:

- `haltest stress [seconds]` (default 60): `dd`, `tex7`, `d3d8` and a
  second `d3d8` at once.
- `haltest sb`: two `sb8` children whose BEGINs and ENDs are forced to
  interleave.
- `haltest kill [n]` (default 20): n times, a `kill` child is terminated
  (`TerminateProcess`) at a random 0 to 50 ms after its announcement
  while a `d3d8` child runs for the whole test; then a `dd` pass.
- `haltest abandon`: sets `LockTest` bit 0 through `ContextCreate`'s
  re-read, runs one `tex7` iteration (the lock is left owned), then a
  `dd` child.

### 8.2 The race, before and after

1. Unlocked (`LockOff` = 1), `LockHoldMs` = 20, `haltest stress 60`:
   the log has "entered while CreateSurfaceEx is inside" lines (the
   existing detector); expected in the hundreds. Any `FAIL` lines are
   recorded as the race's symptoms. This is the reproduction: the
   original line of 2026-11-07 was a death, not a race (§2), so there is
   no other one to reproduce.
2. `LockOff` = 0, same run: 0 "entered while" lines, 0 failures, the
   lock's stats line shows `n_waited` above 0 and `max_wait_ms` about
   20, no takeover.
3. `LockHoldMs` = 0, `haltest stress 300`: 0 failures; `n_waited` is
   whatever it is (expected near 0).

### 8.3 Owner death

- `LockHoldMs` = 2000, `haltest kill 5`, and once from the host with
  nvagent, to kill from outside the guest's own process tree:

      R="python3 tools/remote/nvremote.py --host 127.0.0.1 --port 9898"
      $R run 'D:\BENCH\HALTEST.EXE role kill'      # prints the pid
      sleep 1; $R kill --hard --keep-mode <pid>
      $R run --wait --timeout 120 'D:\BENCH\DDTEST.EXE desktop'

  Expected in the log: `lock: owner pid X (tid Y) died inside
  CreateSurfaceEx after N ms: taken over by <entry> (pid Z)`, the dropped
  words, no 3 s line (the takeover is within 64 ms), the `d3d8` child's
  checks still ok, `ddtest desktop` 0 failures, the VxD's BO count back
  at its start value (`ddtest reclaim`'s BO_STATS check).
- `haltest abandon`: the `dd` child's first entry logs the 3 s line three
  times, then the takeover at 10 s (`n_stolen` 1), then passes. The same
  thread re-entering is the abandon rule: `haltest abandon same` (the
  `tex7` child itself goes on for 10 more iterations): one
  "left without leaving" line, no wait.
- Motorhead's ContextCreate death (2026-11-10) is the field case; it is
  fixed since, so there is nothing to rerun.

### 8.4 Regression and cost

- `ddtest`, `d3dtest`, `d3d8test`, `gammatest`: 0 failures, as before
  (273 / 273 / 326 lines on record).
- `gdibench check` while `haltest stress` runs (GDI beside the HAL: no
  change expected, the lock does not involve nv50.drv).
- 3DMark2001 SE with `LockOff` 1 and 0, the profile's lines, Motorhead's
  Z lock: §5.6. A stats line with `n_waited` 0 in a single-process
  benchmark is itself a result.

## 9. Steps

Each is one commit (`p11: ...` on the work branch) with its check.

| # | Step | Check |
| --- | --- | --- |
| 1 | `hal32/lock.h`: the struct and `hal_lock_enter/leave/leave_fault` as static inline code over six hooks (thread id, process id, process alive, tick, sleep, log), no `windows.h`; `hal32/tests/test_lock.c` with pthreads and fake hooks: exclusion (4 threads, a counter), nesting, the abandon rule, dead-owner takeover, the pid-cleared window, the 3 s line's contents, the 10 s takeover, the old owner's late leave | `make test` |
| 2 | `LockHoldMs` in the unlocked HAL (CreateSurfaceEx) and `hal_reg_dword` reads at DriverInit/ContextCreate | `make win98`; with 20 ms, `d3d8test` still 0 failures |
| 3 | `tools/win98/haltest` (roles and subcommands of §8.1; `abandon` reports SKIP until step 6), Makefile, package, `docs/testing.md`, `docs/tools.md` | §8.2 item 1 in the VM: the overlap lines and symptoms recorded in `docs/ddi/runtime.md` |
| 4 | `vxd()`: a slot of `procs[]` is claimed with a compare-exchange on its `pid` (the one table reached from `hal_log`, which waiters call without the lock) | `ddtest`, `d3d8test` 0 failures; `haltest stress 60` no "VxD handle ... dropped" lines beyond the baseline |
| 5 | The lock in `hal_enter`/`hal_leave` (`save[0]` = this call took it, `save[1]` = the outer `what`), `LockOff`, the stats line, `PW_HALLOCK`; `Flip32` sets `flip_entry` after the lock is taken (a flag to `hal_enter`), `DriverInit` and `DllMain` (attach, detach, `d3dhw_fini`; `finishing` goes) take it; waiting, the 3 s line and the 10 s takeover without recovery yet | §8.2 items 2 and 3; §8.4 regression runs |
| 6 | `hal_recover` and its four callers (dead owner, 10 s takeover, abandon rule, terminating detach); `hal_drop_dead_batch`/`last_enter` removed; `chan_init` drops unkicked words of an earlier load; `LockTest` | §8.3 |
| 7 | State blocks per context: `hal32/d3d/sb.h`, `hal32/tests/test_sb.c`, dp2.c uses it; `sb_recording` gone | `make test`; `d3d8test` (its state-block scenes) 0 failures; `haltest sb` |
| 8 | Census as a permanent switch (optional): `_ConfirmWin16Lock` imported by ordinal 96 through a small `.def` import library (the ordinal is `NONAME`; `check_imports.py` must accept an ordinal import from KERNEL32), `LockCensus` = 1 logs per entry point with/without at powers of two, and the 3 s line says whether the waiter holds the Win16 lock | the table of §2 again from 3DMark2001 SE, one DX7 and one DX8 game of `tests/games.md`, filling the "?" rows; findings in `docs/ddi/runtime.md` |
| 9 | Cost on record (§5.6) | numbers in `docs/hw/STATUS.md` and `docs/testing.md` |
| 10 | Documents: `docs/architecture.md` §5 (the lock, recovery), `hal32/README.md`, the header comment of `hal32/hal.h`, `docs/ddi/runtime.md` §5/§10, `docs/compat.md` (3DMark2001 entry), item 11 deleted from `docs/open-points.md`, this plan's step status | `git grep "nothing serialises"` finds nothing stale |

Steps 1 to 4 change no behaviour. Step 7 does not depend on 5 and 6.

## 10. Risks and open questions

- **The census is from four test programs.** DriverInit, DllMain,
  GetFlipStatus, the Clear callbacks, ContextDestroyAll and everything
  3DMark2001 and games do are not measured (step 8). The design does not
  depend on the answer (it locks every entry), only the contention
  estimate does.
- **A holder that needs the Win16 lock deadlocks against a waiter that
  holds it** (§5.3) until the 10 s takeover. The HAL's imports are
  audited by DLL name only (`check_imports.py --only-dlls`); an audit by
  function (a deny list of the KERNEL32 exports that start with the
  thunk pattern) would make the rule mechanical. Not in the steps.
- **A takeover from a live owner** (10 s) puts two threads inside. It is
  logged and is today's state; a slow but healthy owner (a VxD call that
  holds interrupts off for seconds stops `GetTickCount` too, so it does
  not count) would have to be seen first.
- **Tables broken by a death in mid-update** are not repaired (§5.5).
- **Thread ids across processes** being unique rests on the disassembly
  and the logged values; the lock also compares the pid.
- **`hal_process_alive` and reused pids**: a dead owner whose pid a new
  process took looks alive for 10 s.
- **Fairness and `Sleep(1)`**: a waiter's latency is at least a timer
  tick once it has slept; `max_wait_ms` shows whether that matters.
- **Recovery resets per-call state of a live context** only after a
  death or takeover; a context of the dead process is destroyed by
  DDHELP right after.
- **The lock does not cover**: an application writing a locked surface
  (no Unlock callback), nv50.drv's GDI channel against the HAL (open
  point unchanged), the VxD's own state (it has its own interrupt lock).
- **Dev loop**: on 2026-11-14 `D:\DEVCOPY.BAT` did not copy the driver
  files at two boots in a row (`C:\WINDOWS\SYSTEM\NV50*.*` stayed at
  2026-11-13 22:45 with newer files in `D:\NV50`); the HAL was replaced
  in the running guest instead (kill DDHELP, `nvremote put`). Until that
  is understood, check the installed file's size and date after every
  deploy (`nvremote ls 'C:\WINDOWS\SYSTEM\NV50HAL.DLL'`).

## 11. Changes during the implementation (2026-11-14)

What the implementation found that this plan did not say, and what it
changed. Evidence in `docs/ddi/runtime.md` section 5 and the commits.

1. **The census (step 8) came before the baseline (step 3).** The baseline
   needs to know which entries arrive without the Win16 lock; LockCensus
   counts them per process (KERNEL32 ordinal 96 through
   `hal32/k32ord.def`; `check_imports.py` accepted the ordinal import as
   it was).
2. **Section 2's consequence and section 8.2 item 1 do not hold: the
   overlap cannot be forced.** DX7 texture creation sends every
   CreateSurfaceEx without the Win16 lock, D3D8 a third of them, and with
   each held 20 ms (LockHoldMs 20) beside three other processes for 60 s
   the "entered while" detector logged nothing; the other processes
   slowed down instead of getting in. Something besides the Win16 lock
   (DirectDraw's cross-process critical section, unverified) serialises
   the callbacks. The lock stays as designed (section 5): what it covers
   in the runs on record is a death inside an entry (section 8.3), the
   entries outside the runtime's locks (DllMain, DriverInit) and the
   runtimes and programs not measured. Section 8.2 items 2 and 3 become
   "the same runs with the lock: 0 failures beyond the baseline's, and
   n_waited about 0"; the lock's exclusion itself is test_lock's (host,
   4 threads).
3. **`haltest stress` found two bugs that are not races.** (a) The 2D
   engine's cached source surface stayed "valid" across a fill after a
   resolve had changed it (`hal32/blt.c`, fixed with the tool); (b) a
   D3D8 process draws with a texture released four textures earlier, or
   with none, in 0.03 to 1 % of its draws when another DirectDraw
   process runs beside it (none in 98334 draws alone): fixed the same
   day (DestroySurface found handle entries by the DX8 runtime's dead
   CreateSurfaceEx locals, `hal32/d3d/hown.h`, `docs/ddi/runtime.md`
   section 9).
4. **haltest**: the dd role retries DDERR_SURFACEBUSY (the runtime's
   answer while another process holds a video-memory lock, runtime.md
   section 5); the video-memory check is the parent's, after every child
   is gone (a tex7 child cannot tell its own leak from the others'
   allocations); roles `mix` (d3d8 and dd in one process) and role lists
   for `stress` were added to tell what needs two processes.
5. **LockTest is read at ContextCreate and aimed at one process.**
   DriverInit ran once per boot in these runs (runtime.md section 2), so
   the arming read must come from a ContextCreate; the arming process's
   own device creation would then take the arm, so `LockTestPid` names the
   process whose next CreateSurfaceEx leaves (haltest: a D3D8 device of
   the parent reads LockTest 0, then 1 with the child's pid).
6. **hal_drop_dead_batch stays for LockOff only** (the detector of before
   the lock, as section 5.7 says LockOff keeps); with the lock a death
   inside is the takeover's (hal_recover).
7. **Section 8.3: the HAL's part passes, the runtime wedges.** Four
   deaths inside CreateSurfaceEx taken over at once and the D3D8 child's
   checks right; but after two to four kills DDRAW.DLL's other clients
   stop inside DirectDraw (also with LockOff), so `haltest kill`'s dd pass
   cannot run there: the test is good for up to about three kills per
   boot (runtime.md section 10).
8. **Section 7: per-context recording, and a hang it found.** The D3D8
   runtime sends a block whole at EndStateBlock (runtime.md section 5),
   so `haltest sb` cannot make two recordings interleave in the HAL; it
   checks that two processes' blocks stay right (20 rounds, 0 wrong). The
   per-context arena (`hal32/d3d/sb.h`) went in as planned. test_sb found
   that the old compaction looped for ever when a live block was empty (a
   recording before its first token): "the lowest block at or above
   top" chose the same empty block again. Compaction now walks the blocks
   in (offset, index) order.
9. **Step 8 half done.** LockCensus is in (item 1 above); its table
   from 3DMark2001 SE is in runtime.md section 5. The two games are not:
   they need someone at the keyboard (`docs/open-points.md`). The 3 s
   line says whether the waiter holds the Win16 lock (`haltest abandon`:
   it did, a CanCreateSurface).
10. **The cost is on record in `docs/compat.md` and `docs/testing.md`,
   not `docs/hw/STATUS.md`**, which became the phase-gate log on
   2026-11-13. The profile's per-entry time was not used for the A/B:
   with 0.69 million acquisitions a 3DMark2001 run and the 3DMarks
   within 0.05 % (inside the 0.5 % spread between runs), the lock's cost
   is below what a profile run's own probes would show.

## 12. Steps and commits (2026-11-14, branch `p0-hw-bringup`)

| # | Step | Commit | Check |
| --- | --- | --- | --- |
| 1 | `hal32/lock.h`, `hal32/tests/test_lock.c` | dd0c50b | `make test` (test_lock: exclusion, nesting, abandon, dead owner, pid window, loud line, 10 s takeover, late leave) |
| 2 | `LockHoldMs` | a921768 | LockHoldMs 20, d3d8test 0 failures |
| 8 | LockCensus (moved before step 3) | ddbdfb3 | the counts per process in runtime.md section 5 |
| 3 | `tools/win98/haltest`, the unlocked baseline | 38d35c0 | no overlap at all (section 11 item 2) |
| - | blt: a fill leaves the cached 2D source unknown (found by haltest) | 6cfe0e1 | `haltest mix` 296 of 300 wrong before, 0 after |
| 4 | `procs[]` slots by compare-exchange | 6352a2c | ddtest, d3d8test 0 failures; no "VxD handle ... dropped" |
| 5 | the lock in hal_enter/hal_leave, DriverInit, DllMain; LockOff; stats; PW_HALLOCK | 59c7e81 | stress 60 (LockHoldMs 20) and 100 (0): 0 waits, as LockOff |
| 6 | hal_recover; LockTest (+ LockTestPid) | 18f13c5 | abandon, abandon same, kill, nvagent kill (section 11 items 5-7) |
| 7 | state blocks per context, `hal32/d3d/sb.h`, test_sb | 9fd07de | d3d8test 0 failures, haltest sb 20 rounds 0 wrong; the compaction hang fixed |
| 9 | the cost on record | d48bd28 | 3DMark2001 SE A/B, ddtest rate, d3d8test present |
| 10 | documents; item 11 out of `docs/open-points.md` | this commit | `git grep "nothing serialises"` finds only this plan's account of before |

Regression gates on the final HAL (2026-11-14): ddtest 273 lines, d3dtest
296, d3dtest legacy 109, d3d8test 341, d3d8test fsaa 144, gammatest 176:
0 failures each.
