# Item 12: crash protection around the HAL entry points

Plan, 2026-11-14 (stabilisation item 12, `docs/open-points.md` section 2).
**Implemented on 2026-11-14**: the steps and their commits are in section
14, what the implementation found and changed in section 13; sections
0-12 are the plan as written (from the code and the documents, before
anything ran in the guest), and where they disagree with section 13,
section 13 holds. The measured facts are in `docs/ddi/runtime.md`
section 10; the logs of the runs in `~/nvlegacy-traces/2026-11-14-seh/`.

## 0. Summary

- Every entry point of nv50hal.dll runs inside one structured-exception
  frame, linked at `fs:[0]` by a 20-instruction assembly trampoline
  (`hal_guard_run`) and unlinked on the way out. No pointer validation is
  added to any path.
- A fault inside an entry reaches the frame's handler first (it is the
  innermost frame of the faulting thread). The handler, in this order:
  logs the fault (entry point, pid, tid, code, fault address, EIP, the
  registers) before anything else; writes the entry's error answer into
  the callback's data; runs `hal_leave_fault` (unkicked words dropped,
  state emitted again, the lock given back); unwinds the frames below
  with KERNEL32's `RtlUnwind`; and resumes in the trampoline, which
  returns the error to the runtime as if the callback had returned it.
- The process is never terminated: `TerminateProcess` inside DirectDraw
  wedges DDRAW.DLL's other clients (runtime.md section 10).
- A Direct3D context that faults 16 times is dead: its entries answer
  with an error without running. DirectDraw entries are never refused.
- Registry switches: `SehOff` (no frame, for the A/B), `SehTest`,
  `SehTestPid`, `SehTestAfter`, `SehTestCount` (fault injection).
- Cost: about 35 instructions per entry, no call out of the DLL;
  expected below 10 ns (the lock is 15 ns). Measured in step 6.

## 1. What the code does today

Verified in the tree at 58e8a1e:

- Every callback the HAL hands the runtime is a wrapper `X32(d)` of the
  form `DWORD save[HAL_SAVE]; hal_enter("X", save); r = X32_body(d);
  hal_leave(save); return r;` (24 wrappers: `git grep -n hal_enter
  hal32`), each taking one pointer, stdcall. `DllMain` uses
  `hal_lock_dllmain`/`hal_unlock_dllmain` instead. Variations:
  `PROF_ENTRY` after the enter (Blt, Flip, Lock, DrawPrimitives2,
  Clear2), `d3dtex_gpu_written()` after Blt's body, `hal_hold` and
  `hal_lock_test_abandon` in CreateSurfaceEx, `HAL_E_NOPOLL` for Flip and
  DriverInit, `hal_lock_settings()` before DriverInit's enter.
- `hal_leave_fault(save)` (`hal32/vxd.c`) exists and has no caller: for
  an entry that holds the lock (`SV_LOCKED`) it runs
  `hal_recover(RECOVER_FAULT)` (`chan_drop_unkicked`: `pb_drop_unkicked`,
  `st_valid = FALSE`, `d3dhw_state_lost`; `d3d_call_forget`;
  `prof_reset_stack`; one log line) and `hal_lock_leave_fault`, which
  gives the lock back whatever the depth. With `LockOff` it does nothing.
- Until a handler exists, a fault leaves the lock owned: the same
  thread's next entry is the abandon rule, anybody else waits 10 s
  (`hal32/lock.h`).
- The HAL has no assembly file; inline `__asm__` is used in four places
  (`hal32/nv50hal.c`, `hal32/prof.h`). All sources go to one `gcc`
  invocation (`hal32/Makefile`), linked `-nostartfiles -nodefaultlibs`,
  imports from KERNEL32, USER32, ADVAPI32 only (`check_imports.py
  --only-dlls`), stripped (`-s`), no map file.
- `RtlUnwind`, `RaiseException`, `IsBadReadPtr`,
  `UnhandledExceptionFilter` are exports of Win98 SE's KERNEL32
  (`tools/win98/exports/win98se/kernel32.txt` lines 537, 507, 413, 664);
  MinGW's `libkernel32.a` binds `RtlUnwind` to KERNEL32.dll (a test link
  on the host, 2026-11-14).
- `hal_log` keeps a per-thread slot in `log_in[]` while it is in the
  ring path (`hal32/nv50hal.c log_out`); a fault there leaves the slot
  taken, and that thread's later lines go to the port only.
- The 16-bit side never calls a HAL function: nv50.drv hands DirectDraw
  the DLL's name and the block (`drv16/dd.c` DDGET32BITDRIVERNAME); the
  callback tables hold flat 32-bit addresses that DDRAW16 only reads
  (through 16:16 pointers, `hal32/nv50hal.c far16`). nv50core.vxd is
  reached by `DeviceIoControl` and calls nothing in ring 3.

## 2. What Windows 98 does with a fault in a callback

### 2.1 On record

- The faults seen were not swallowed by the runtime: they ended in
  KERNEL32's fault dialog ("invalid page fault in module <unknown> at
  0000:b0106fc4", 2026-11-03; "the screen frozen behind the fault
  dialog", 2026-11-07; runtime.md section 10). The dialog is what the
  outermost frame of a thread does when no frame below it took the
  exception. So on those threads the exception was dispatched through
  the frame chain while the runtime's locks (and for most entries the
  Win16 lock, runtime.md section 5) were held, and the hang is what
  comes after: a dialog that needs USER and GDI, which wait for the
  locks the faulting thread still holds. `open-points.md` says "the
  runtime catches it"; the evidence says the runtime does not catch it.
  Either way a frame of ours is below the runtime's and is asked first.
- A thread that leaves a callback without `hal_leave` and goes on is
  harmless to the HAL since item 11 (`haltest abandon same`), and the
  runtime itself does not mind a callback that returns an error.
- Killing the process instead is not an option (the wedge, runtime.md
  section 10), and the HAL is not loaded into the application
  (runtime.md section 2), so nothing per process (an unhandled-exception
  filter, a per-process hook) can be installed from it reliably.

### 2.2 Relied on, from the literature, not yet seen in this VM

These are the Win32 structured-exception rules as Windows 95/98
implement them for ring-3 code (M. Pietrek, "A Crash Course on the
Depths of Win32 Structured Exception Handling", MSJ January 1997, from
memory; every `__try` in a Microsoft C program on Win9x, DDRAW.DLL
included, depends on the same rules). Each is **unverified** here and
is checked by step 0 (sehtest) and step 1 (the first fault in the HAL):

- F1. A processor fault in ring-3 32-bit code is turned into an
  exception on the faulting thread and dispatched by KERNEL32 on that
  thread's own stack, below the faulting frame, through the chain at
  `fs:[0]`, innermost frame first. Windows 98 has no vectored handlers
  and no handler validation (SafeSEH came later).
- F2. A handler is called as `int __cdecl h(EXCEPTION_RECORD *,
  void *frame, CONTEXT *, void *)`; returning 1 passes the exception on.
- F3. A handler may call `RtlUnwind(frame, 0, rec, 0)` (stdcall), which
  calls the handlers of the frames below `frame` with
  `EXCEPTION_UNWINDING` set, leaves `fs:[0]` at `frame`, preserves only
  ESP and EBP, and then the handler may load its own stack pointer and
  jump instead of returning (what `_except_handler3` does).
- F4. `RtlUnwind` in KERNEL32 4.10.2222 does not thunk to 16-bit code
  and does not take the Win16 lock.
- F5. Nothing in the dispatch itself needs a lock that another thread
  can hold while it waits for the runtime's locks. For entries that
  arrive with the Win16 lock the dialogs of 2.1 are evidence; for those
  that arrive without it (CreateSurfaceEx, GetDriverInfo, DriverInit)
  there is none.
- F6. A frame whose record lies on the application's stack and whose
  handler lies in a shared-arena DLL (0xB01xxxxx) is accepted.
- F7. The chain at `fs:[0]` is valid at every entry: also for DDHELP's
  cleanup thread, for callbacks reached during a mode change (which the
  16-bit side starts), and in `DllMain`.

## 3. Decision: a frame, not validation

A frame of our own at `fs:[0]` around every entry; no validation added.

- Validation cannot see the faults on record. The msvcrt import was a
  call to an address with nothing mapped; the stale locals and the DX8
  temporary locals pointed at memory that was mapped and held something
  else until one day it did not. `IsBadReadPtr` says "readable" for the
  second kind and cannot be asked about the first.
- `IsBadReadPtr` and `VirtualQuery` cost a frame of their own or a call
  into VMM per pointer; DrawPrimitives2 follows dozens of pointers per
  call. The owner's condition is no such call on a hot path.
- What validation does well stays where it is: owner checks before
  reading another process's data (`hown.h`, `clear_entry`), bounds on
  token streams (`token_end`), the marker page of `vxd.c`.
- A frame costs the same for every entry, catches every kind of fault
  inside the entry (also in KERNEL32 calls and the runtime's parser
  callback made from it), and is the hook `hal_leave_fault` was left
  for.
- Not covered, by construction: a fault in ring 0 (inside a
  `DeviceIoControl`, the VxD), a stack that is itself gone (the
  dispatcher cannot run), memory the HAL overwrote before it faulted, a
  hang without a fault (the lock's 3 s line and the fence timeouts are
  for those).

Why `RtlUnwind` and a jump (F3) rather than a changed `CONTEXT` and
"continue execution": the first is the path every Microsoft-compiled
`__except` takes on this system, and it runs the unwind handlers of the
frames between the fault and ours (a KERNEL32 call or the runtime's
parser callback may have one). The second (set `Eip`/`Esp` in the
context, return 0) needs no import and is the fallback if step 0 shows
`RtlUnwind` misbehaving or thunking; sehtest measures both.

## 4. Entry points

All are reached by a near call from 32-bit code on a Win32 thread; none
from 16-bit code or from the VxD (section 1). "No." is the number
`SehTest` uses. The fault answer is what the runtime gets after a
fault: the value in the data's result field, and the return value.

| No. | Entry | Table | Result field | Fault answer |
| --- | --- | --- | --- | --- |
| 1 | DriverInit | export | none | returns 0 |
| 2 | DllMain | loader | none | attach: FALSE; detach: TRUE |
| 3 | GetDriverInfo | DDHALINFO.GetDriverInfo | `ddRVal` | `DDERR_GENERIC`, `dwActualSize` 0, HANDLED |
| 4 | CanCreateSurface | DDHAL_DDCALLBACKS | `ddRVal` | `DDERR_GENERIC`, HANDLED |
| 5 | CreateSurface | DDHAL_DDCALLBACKS | `ddRVal` | same |
| 6 | WaitForVerticalBlank | DDHAL_DDCALLBACKS | `ddRVal` | same |
| 7 | GetScanLine | DDHAL_DDCALLBACKS | `ddRVal` | same |
| 8 | DestroySurface | DDHAL_DDSURFACECALLBACKS | `ddRVal` | same |
| 9 | Lock | DDHAL_DDSURFACECALLBACKS | `ddRVal` | same |
| 10 | Blt | DDHAL_DDSURFACECALLBACKS | `ddRVal` | same |
| 11 | GetBltStatus | DDHAL_DDSURFACECALLBACKS | `ddRVal` | same |
| 12 | Flip | DDHAL_DDSURFACECALLBACKS | `ddRVal` | same |
| 13 | GetFlipStatus | DDHAL_DDSURFACECALLBACKS | `ddRVal` | same |
| 14 | GetAvailDriverMemory | GUID_MiscellaneousCallbacks | `ddRVal` | same |
| 15 | CreateSurfaceEx | GUID_Miscellaneous2Callbacks | `ddRVal` | same |
| 16 | GetDriverState | GUID_Miscellaneous2Callbacks | `ddRVal` | same |
| 17 | DestroyDDLocal | GUID_Miscellaneous2Callbacks | `ddRVal` | same |
| 18 | ContextCreate | D3DHAL_CALLBACKS | `ddrval` | `DDERR_GENERIC`, HANDLED |
| 19 | ContextDestroy | D3DHAL_CALLBACKS | `ddrval` | the slot freed if it is still there (`id = 0`, `d3d_decl_forget`), `DD_OK`, HANDLED |
| 20 | ContextDestroyAll | D3DHAL_CALLBACKS | `ddrval` | every slot of `dwPID` freed (as 19), `DD_OK`, HANDLED (since 2026-11-17; section 13 item 10) |
| 21 | SetRenderTarget | D3DHAL_CALLBACKS2 | `ddrval` | same |
| 22 | Clear | D3DHAL_CALLBACKS2 | `ddrval` | same |
| 23 | Clear2 | D3DHAL_CALLBACKS3 | `ddrval` | same |
| 24 | ValidateTextureStageState | D3DHAL_CALLBACKS3 | `ddrval` | same |
| 25 | DrawPrimitives2 | D3DHAL_CALLBACKS3 | `ddrval` | `DDERR_GENERIC`, `dwErrorOffset` 0, HANDLED |

- HANDLED with an error, never NOTHANDLED: NOTHANDLED sends a Blt or a
  Lock to DirectDraw's emulation, which comes back through Lock, and
  makes the runtime free a surface from heaps it does not have.
- Not registered, so not in the table: Unlock, SetColorKey,
  AddAttachedSurface, FlipToGDISurface, the overlay, palette and
  execute-buffer callbacks (`DriverInit`). The parser callback
  (`d3d_parse_unknown`) is a call out of the HAL from inside
  DrawPrimitives2: a fault in it is DrawPrimitives2's.
- What the application sees for each answer (which DirectDraw or
  Direct3D error, whether a D3D8 device goes on drawing after a failed
  batch) is **unverified**; the tests of section 7 record it.

## 5. The mechanism

New files: `hal32/seh.h` (portable part: the guard record, the stage
machine, the code filter, the budgets; hooks like `lock.h`, no Windows
types, tested on Linux), `hal32/guard.c` (the trampoline, the handler's
Windows side, `hal_call`, the switches and the injection).

### 5.1 The frame

```c
/* hal.h */
struct hal_entry {
    const char *name;                       /* "Blt" */
    DWORD (*fn)(void *d, DWORD *save);      /* hal_enter ... body ... hal_leave */
    DWORD (*fault)(void *d);                /* the fault answer (section 4): writes the result field, returns the value */
    DWORD no;                               /* section 4's number */
};
struct hal_guard {
    struct hal_guard *prev;                 /* +0  the registration record: fs:[0]'s chain */
    void *handler;                          /* +4 */
    DWORD esp;                              /* +8  the trampoline's stack pointer after its pushes */
    const struct hal_entry *e;              /* +12 */
    void *d;                                /* +16 */
    DWORD stage;                            /* +20 the handler's progress (5.2) */
    DWORD save[HAL_SAVE];                   /* +24 hal_enter's save area */
};
DWORD hal_call(const struct hal_entry *e, void *d);
```

`hal_call` (guard.c): a `struct hal_guard g` on its stack, `g.e`, `g.d`,
`g.stage = 0`, `g.save[0] = 0`; with `hal_seh_off` it returns
`e->fn(d, g.save)`, else `hal_guard_run(&g)`. The offsets are asserted
with `SASSERT`. The trampoline, as a top-level `__asm__` in guard.c
(assembled with the HAL's flags on the host, 2026-11-14; not run):

```
_hal_guard_run:                 /* DWORD __cdecl hal_guard_run(struct hal_guard *g) */
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl 20(%esp), %eax         /* g */
    movl %esp, 8(%eax)
    movl $_hal_seh_handler, 4(%eax)
    movl %fs:0, %edx
    movl %edx, (%eax)
    movl %eax, %fs:0
    leal 24(%eax), %edx
    pushl %edx                  /* save */
    pushl 16(%eax)              /* d */
    movl 12(%eax), %edx
    call *4(%edx)               /* e->fn(d, save) */
    addl $8, %esp
    movl 20(%esp), %edx
    movl (%edx), %ecx
    movl %ecx, %fs:0
1:  popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret
_hal_guard_resume:              /* void __cdecl hal_guard_resume(struct hal_guard *g, DWORD ret): does not return */
    movl 4(%esp), %edx
    movl 8(%esp), %eax
    movl 8(%edx), %esp
    movl (%edx), %ecx
    movl %ecx, %fs:0
    cld
    emms                        /* an x87 stack the fault left part-filled: all empty, the control word untouched */
    jmp 1b
```

The wrappers become (a macro in hal.h; `sc` is `static` or empty):

```c
#define HAL_ENTRY(sc, fn32, T, name, no, FAULT_BODY)                                      \
    static DWORD fn32##_in(void *p, DWORD *save);                                         \
    static DWORD fn32##_fault(void *p) { T d = (T)p; (void)d; FAULT_BODY }                \
    sc DWORD WINAPI fn32(T d)                                                             \
    {                                                                                     \
        static const struct hal_entry e = { name, fn32##_in, fn32##_fault, no };          \
        return hal_call(&e, d);                                                           \
    }
```

and today's wrapper body moves unchanged into `fn32##_in` (the local
`save` becomes the parameter). `DriverInit` passes its DWORD as the
pointer; `DllMain` passes a struct of its three arguments and keeps the
SSE2 check in front of `hal_call`. `hal_enter` still gets the address
of the save area for the abandon rule: it is inside `g`, on the stack
at the entry's depth, so nested entries are deeper as before.

### 5.2 The handler

`hal_seh_handler(rec, frame, ctx, disp)`, `frame` being the
`struct hal_guard`. It is a stage machine: `g->stage` is advanced
*before* each stage runs, so a fault inside a stage brings the handler
in again (the dispatcher's nested exception reaches the same frame) and
it goes on with the next stage. Nothing in it sleeps, thunks, shows a
dialog or terminates anything.

Before the stages:

- `rec->ExceptionFlags & (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND)`:
  a frame above is unwinding through an entry that will never return.
  If stage 3 has not run: one line (`FAULT: <entry> unwound from
  above`), then stage 3; return 1.
- A code outside 0xC0000000..0xCFFFFFFF (breakpoints, single step, C++
  and application-defined exceptions): return 1, the exception passes
  on. Everything inside is taken: access violation, in-page error,
  illegal and privileged instruction, integer and float arithmetic,
  stack overflow.

The stages:

1. **Log** (rule 7: before anything else). First `hal_log_fault()`
   frees this thread's `log_in[]` slots. Then one line through
   `hal_log`:

       nv50hal: FAULT in Blt (pid fffd6f53 tid fffd40a1): c0000005 read of 00000010 at eip b0106fc4 (nv50hal+6fc4); eax .. ebx .. ecx .. edx .. esi .. edi .. ebp .. esp ..; stack .. .. .. .. .. .. .. ..; d b3f01230; lock depth 1; unkicked words 212; fault 1 of this process, 1 in all

   `read of`/`write of` and the address are `ExceptionInformation[0..1]`
   of an access violation; `nv50hal+off` when EIP lies in the image
   (`hal_instance`, `SizeOfImage` from the header); the eight stack
   words are read only if `esp` lies between `&rec` and `g` (the
   handler's own stack is below the faulting frame, the guard above).
   Budget: the first 8 faults of a process in full, then one line at
   every power of two (`seh.h`, a table of 16 pids, the oldest dropped).
2. **The answer**: `g->ret = g->e->fault(g->d)` (a field added to the
   guard); if this stage faults (the data pointer itself is bad), the
   answer is `DDHAL_DRIVER_NOTHANDLED` with nothing written.
3. **Leave**: `hal_leave_fault(g->save)`, extended (5.4). The per-context
   count (5.5).
4. **Unwind**: `RtlUnwind(g, 0, rec, 0)`.
5. **Resume**: a second line (`FAULT in Blt: answered 80004005, handled;
   lock given back` or what was skipped), then
   `hal_guard_resume(g, g->ret)`.

If the handler is entered with `g->stage` already past 5 (it faulted in
the resume line): `hal_guard_resume` at once.

### 5.3 What the callback returns

Section 4's table. The trampoline returns `g->ret` in EAX to the
wrapper's caller with EBX, ESI, EDI, EBP and ESP as they were at entry
and the direction flag clear.

### 5.4 What is restored

`hal_leave_fault(save)` becomes, in this order:

| The entry | What it does |
| --- | --- |
| never got the lock (`save[0]` is 0: the fault was in `hal_enter` while waiting) | nothing: another thread may be inside |
| outermost, with the lock (`SV_LOCKED | SV_OUTER`) | `hal_recover(RECOVER_FAULT)`, `hal_lock_leave_fault` (as today) |
| nested, with the lock (`SV_LOCKED` alone) | `hal_recover(RECOVER_FAULT)`, then `hal_lock_leave` (depth - 1): the outer entry is still running and still owns the lock |
| `LockOff` (a new flag `SV_NOLOCK` set by `hal_enter_flags` on that path) | `hal_recover(RECOVER_FAULT)`, `in_pid`/`in_what` from `save[2..3]` as `hal_leave` does |

`hal_recover` already covers the channel (unkicked words dropped, the
2D state and every context's 3D state emitted again at the next use),
the per-call draw state (`d3d_call_forget`) and the profile's stack. To
add there for a fault: a recording state block of a faulted
DrawPrimitives2 is marked broken and the recording ended (`ctx->sb_rec`,
`sb.h`'s `broken`), since its last token may be half appended.

Not repaired, as after a death (hal-lock-plan section 5.5): a table the
entry was halfway through (a handle entry, a SURFREC, a program-cache
entry, a context slot of a faulted ContextCreate), a buffer object the
faulted CreateSurface had allocated (the VxD frees it with the process,
`BO_OWN`), memory the shader compiler had taken from the process heap.
The first log line names the entry, which names the table.

### 5.5 Marking

- Per context: `D3DCTX.faults`, counted in stage 3 for entries 21 to 25
  when `ctx_of` finds the context. At `SEH_CTX_MAX` (16) the context is
  dead (`D3DCTX.dead`, one line): `ctx_of` returns NULL for it, so
  DrawPrimitives2, Clear2 and the others answer `D3DHAL_CONTEXT_BAD`
  without running; ContextDestroy finds it through a second lookup that
  ignores `dead`. A context that faults on every draw otherwise costs an
  exception dispatch and a log decision per call for as long as the
  application runs.
- Per process: the count of the log budget only. DirectDraw entries are
  never refused: an application must be able to release its surfaces
  and leave.
- Global: faults in all, the last fault's entry, pid and EIP, appended
  to `hal_lock_report`'s line.

### 5.6 Cost

- Per entry with the frame: `hal_call`'s four stores and a test, the
  trampoline's 20 instructions (two reads and two writes through `fs`),
  one indirect call more than today. No call out of the DLL, no locked
  instruction. Estimate 5 to 10 ns; 3DMark2001 SE makes about 0.69
  million entries a run (hal-lock-plan section 11 item 10), so 7 ms in
  a run of minutes.
- With `SehOff`: the stores, the test and the indirect call.
- A fault itself costs a ring transition, the dispatch, two log lines
  and the recovery: measured by sehtest (step 0) and bounded by 5.5.
- Measured in step 6: `SehTest` kind 9 (a million guarded and unguarded
  calls of an empty entry, `prof_tsc`), then the 3DMark2001 SE A/B.

### 5.7 Switches (`HKLM\Software\nvlegacy\nv50`, DWORD, absent = 0)

Read in `hal_lock_settings` (DriverInit and every ContextCreate), a new
value logged, like the lock's.

- `SehOff` = 1: no frame (`hal_call` calls the entry directly). A fault
  then does what it did before item 12.
- `SehTest` = `kind << 8 | entry` (section 4's number, 0: every entry):
  arms when a read finds a value that is not 0 and differs from the
  read before (as `LockTest`), consumed in the HAL's copy.
- `SehTestPid`: only that process (0: any).
- `SehTestAfter` = n: the fault comes at that process's (n+1)-th call
  of the entry after arming.
- `SehTestCount` = n: n calls in a row fault (0: one).

The injection point is the end of `hal_enter_flags` (the lock is held,
the entry has begun): `if (seh_test_armed) hal_seh_test(what, save)`,
one load and a branch when not armed. Kinds:

| Kind | What |
| --- | --- |
| 1 | read of address 0x10 |
| 2 | write to address 0x10 |
| 3 | call of address 0xFF0 (EIP outside any module: the msvcrt case) |
| 4 | integer division by zero |
| 5 | `ud2` |
| 6 | three method words written to the channel and not kicked (`pb_space`, `pb_begin` with one of two data words), then kind 1; only when `chan_ready()` |
| 7 | kind 1, and the handler's log stage faults too (a flag the handler consumes) |
| 9 | no fault: the cost measurement of 5.6, logged |

## 6. Fault injection from the guest: `haltest fault`

Added to `tools/win98/haltest`:

- `haltest fault arm ENTRY KIND [AFTER [COUNT [PID]]]`: writes the
  switches, and makes the HAL read them the way `sub_abandon` does
  (`SehTest` 0, a D3D8 device of the parent; the value, a second
  device); with no PID the next process to call the entry takes it.
  Then any program can be run against the armed HAL.
- `haltest fault ENTRY KIND [AFTER [COUNT]]`: the whole case. A
  bystander child (`d3d8` when the victim is a DirectDraw role, `dd`
  when it is a Direct3D role) runs throughout; the victim child (role
  by entry: `dd` for 4, 5, 8-11, 14; `tex7` for 15 without the Win16
  lock; `d3d8` for 15, 17-19, 23, 25) is started stopped on an event,
  the HAL armed for its pid, then released. The victim's own checks may
  fail (they are printed as `fault: victim: n check(s) failed`, not
  counted); counted as failures: the victim does not end by itself
  within 60 s, the bystander has a failed check, a `dd` pass of 200
  iterations afterwards fails, video memory or the VxD's BOs are not
  back (the existing leak check; a faulted CreateSurface's BO goes with
  the victim's process).
- `haltest fault all KIND`: the above for each entry that has a role.

Entries without a role (1, 2, 3, 6, 7, 12, 13, 16, 20-22, 24) are
reached with `fault arm` and an existing program: `ddtest` (Flip,
GetFlipStatus, WaitForVerticalBlank, GetScanLine, full screen),
`d3dtest legacy` (SetRenderTarget, Clear if called), 3DMark2001 SE
(ValidateTextureStageState). DriverInit and DllMain cannot be armed
before they run in a boot where they run once; they are covered by the
frame's test in sehtest and by reading the code.

## 7. Tests and pass criteria

Log checks are greps of the debugcon log of the run.

| # | Case | Run | Pass |
| --- | --- | --- | --- |
| A | the frame alone | `sehtest` (step 0) | `sehtest: done: 0 failure(s)` |
| B | D3D8, one process | `haltest fault 25 1`, `25 3`, `25 4`, `25 5`, `25 6`, `25 7`, `18 1`, `19 1`, `15 1` | each `haltest: done: 0 failure(s)`; per fault exactly one `FAULT in <entry>` line with the entry's name, the victim's pid, the code and an EIP inside nv50hal (kind 3: EIP 00000ff0), one `recovered for the fault handler` line (kind 6: at least 3 words dropped), one `answered` line; no `lock: .* waits`, no `without leaving`, no `taken over` line; `hal_lock_report`: abandoned, stolen and dead unchanged |
| C | DX7 and DirectDraw, one process | `haltest fault 10 1`, `9 1`, `5 1`, `8 1`, `15 1` (tex7: without the Win16 lock, F5); `haltest fault arm 25 1 50` then `d3dtest`; `haltest fault arm 12 1 20` then `ddtest` | as B; `d3dtest` and `ddtest` run to their `done` line (their failure counts are recorded, not judged) |
| D | a second process alongside | every `haltest fault` run has the bystander; plus `haltest fault arm 25 1 1000 0` during `haltest stress 60` | the bystander and the three other stress children 0 failures |
| E | a context that faults every time | `haltest fault 25 1 0 100` | 16 `FAULT` decisions (8 full lines, then the powers of two), one `context n is dead` line, the victim ends by itself, the bystander 0 failures |
| F | Windows stays usable, the lock is free | after B to E, without a reboot: `ddtest desktop`, `haltest stress 20`, `gdibench check`; the desktop answers (`nvremote` screenshot, a window opened) | 0 failures each; no lock wait line |
| G | the fault of a mode change | `haltest fault arm 8 1` then `ddtest modes` (DestroySurface while the runtime frees surfaces after a mode set, F7) | `ddtest` reaches its `done` line; one `FAULT in DestroySurface` |
| H | unprotected, last in a session (it ends in a reset) | `SehOff` 1, `haltest fault 25 1` | recorded only: what Windows does (the dialog, the freeze), as the reproduction of 2026-11-03 |

What each application-visible result was (the HRESULT the victim got
from Blt, Lock, CreateSurface, DrawPrimitive/Present; whether the D3D8
victim's next frames were right) is written down for runtime.md.

## 8. Steps

Each is one commit (`stab: hal: seh: ...`) with its check. Steps 0 and
1 decide; if either fails, stop and write what was seen into this plan
(a section 12 like hal-lock-plan's section 11) before going on.

| # | Step | Check |
| --- | --- | --- |
| 0 | `hal32/seh.h` (guard record, trampoline text as a macro, stage machine and filter over hooks) and a guest tool `tools/win98/sehtest` (CRT-free MinGW EXE, `common/tlog.h`, in the Makefile, the package, `docs/testing.md` 3.2, `docs/tools.md`) that uses it in an ordinary process. Cases: kinds 1-5 caught and answered; EBX/ESI/EDI/EBP/ESP and `fs:[0]` after equal before (loaded with marker values by inline asm around the call); 100 000 faults in a loop (stack and `fs:[0]` unchanged, the time per fault logged); a fault in a second thread; a fault inside the log stage (stage 2 onwards still run); a guard inside a guard (the inner takes its fault, the outer the next); `IsBadReadPtr(1, 1)` and `lstrlenA((char *)1)` in the body (KERNEL32's own frames: our handler not called); `RaiseException(0xE0000001)` in an inner guard under an outer test frame that takes everything (the inner handler sees the unwind once); both recoveries: `RtlUnwind` and jump, and the changed `CONTEXT` (`sehtest ctx`). Also: KERNEL32's `RtlUnwind` read for the thunk pattern (`mov cl, n` / `jmp`, runtime.md section 10) from the guest's KERNEL32.DLL | `sehtest: done: 0 failure(s)` in the VM: F1, F2, F3 hold. `RtlUnwind` thunks or `sehtest` fails while `sehtest ctx` passes: use the context variant in step 2 (stage 4 dropped, stage 5 sets `ctx->Eip/Esp/Eax` and returns 0, the resume label restores `fs:[0]`). Both fail: stop |
| 1 | `hal32/tests/test_seh.c`: the stage machine with fake hooks and fake records (order of the stages, re-entry after a fault in each stage, the unwind path, the filter, the budgets, the dead count); `make test` | `make test` |
| 2 | `hal32/guard.c`, `HAL_ENTRY`, the 25 entries converted, `hal_leave_fault` extended (5.4), `hal_log_fault`, `SehOff`, `-Wl,-Map,$(OUT)/nv50hal.map` in `hal32/Makefile` (the EIP of a log line to a function; the map is not installed) | `make win98` (imports: `RtlUnwind` from KERNEL32 passes the audit); `SehOff` 1 and 0: `ddtest`, `d3d8test` 0 failures |
| 3 | `SehTest` and its companions, `hal_seh_test`, kinds 1-7 and 9; `haltest fault` (section 6) | the first fault in the HAL: `haltest fault 25 1` (with the Win16 lock) and `haltest fault 15 1` with the `tex7` victim (without it): F5, F6. A hang here: reset, read the log's last lines, and try the context variant before anything else |
| 4 | The per-context count and the dead context, the sb recording, the report line (5.4, 5.5) | cases B to E |
| 5 | Cases F, G; the entries reached with `fault arm` (section 6); case H last | section 7 |
| 6 | Cost: `SehTest` kind 9; 3DMark2001 SE default run, vsync off, quiet host (testing.md 4.3), `SehOff` 0 / 1 three runs each way alternating in one boot; `ddtest rate`, `d3d8test present` both ways | the means of the two settings within 0.5 % of each other (the spread between runs on record) and of 23325; numbers into `docs/compat.md` and `docs/testing.md` |
| 7 | Gates (section 9) on the final HAL | 0 failures each |
| 8 | Documents (section 10) | `git grep -n "MinGW C has no"` finds only history and this plan |

## 9. Gates at the end

On the final nv50hal.dll, `SehOff` 0, no `SehTest`:

- `make test` (with test_seh), `make win98` (import and shared-section
  audits pass).
- In the VM: `ddtest`, `d3dtest`, `d3dtest legacy`, `d3d8test`,
  `d3d8test fsaa`, `gammatest`: 0 failures each (273, 296, 109, 341,
  144, 176 lines on record, 2026-11-14), and no `FAULT` line in their
  logs. A `FAULT` line in a gate run is a bug found by the frame: fix
  it, do not count the run as passed.
- `haltest stress 60`, `haltest sb`, `haltest abandon same`: 0 failures
  (item 11's tests still hold with the save area inside the guard).
- 3DMark2001 SE A/B (step 6).
- After every deploy, the installed file's size and date
  (`nvremote ls 'C:\WINDOWS\SYSTEM\NV50HAL.DLL'`, hal-lock-plan
  section 10).

## 10. Documents when done

- `docs/ddi/runtime.md` section 10: the fault entry rewritten in the
  present tense (what the runtime does with a fault, what it does with
  each error answer, the dispatch facts F1-F7 as measured, case H);
  section 5 if the tests show a new fact about the entries.
- `docs/architecture.md` section 5: the frame, the handler's order, the
  dead context, the switches, the cost; section 12 (sehtest, test_seh,
  `haltest fault`).
- `hal32/README.md` and the header comment of `hal32/hal.h` (every
  entry is `HAL_ENTRY`; what a fault does).
- `docs/toolchain.md`: top-level `__asm__` in a MinGW source, `fs:[0]`
  frames without `__try`, the map file.
- `docs/testing.md` 3.2 and `docs/tools.md`: sehtest, `haltest fault`,
  the switches; `docs/compat.md`: the 3DMark2001 SE A/B row.
- `docs/open-points.md` section 2: item 12 removed, the DOS box first;
  anything left over (section 11's open rows) as its own entries.
- `CLAUDE.md` "Current phase" and `docs/roadmap.md`: item 12 done.
- This plan: step status and a section of what the implementation
  found, as hal-lock-plan sections 11 and 12.

## 11. Unverified, and what settles each

| Fact | Settled by | If it does not hold |
| --- | --- | --- |
| F1, F2: a fault reaches our frame first, on the faulting thread | step 0, kinds 1-5 | stop: no frame can work |
| F3: `RtlUnwind` then a jump works on KERNEL32 4.10.2222 | step 0 | the context variant (`sehtest ctx`) |
| F4: `RtlUnwind` does not thunk or take the Win16 lock | step 0, the disassembly | the context variant |
| F5: the dispatch needs no lock for an entry without the Win16 lock | step 3, `haltest fault 15 1` with `tex7` and a bystander | record it; such entries (15, 3, 1) then need their pointers checked before use instead, and the frame stays for the rest |
| F6: a handler in the shared arena, the record on the application's stack | step 3, the first fault | stop and read KERNEL32's dispatcher |
| F7: `fs:[0]` is valid in DDHELP's calls, during a mode change, in `DllMain` | case G; `ddtest reclaim` with `fault arm 8 1 0 1 <DDHELP's pid>` if DDHELP's pid can be had; DllMain by the gates passing with the frame around it | leave the frame off for that entry (a flag in `hal_entry`), say so in runtime.md |
| The trampoline and the handler as written (assembled, never run) | step 0 | fix in sehtest first |
| What the application gets for each fault answer; whether D3D8 goes on after a failed DrawPrimitives2 | cases B, C | choose `DD_OK` for entry 25 if an error stops a device that could have gone on; record it |
| A stack overflow inside the HAL is dispatched at all | not tested | nothing: it ends as today |
| `emms` is enough to leave the x87 state usable after a fault in x87 code | step 0 (a fault with two values on the x87 stack, then 8 pushes) | `fnclex` and a tag reset through `fnstenv`/`fldenv` in the resume path |
| The cost estimate of 5.6 | step 6 | `SehOff` stays the default only if the A/B shows a cost the owner does not accept |

## 12. Risks

- **A fault is a bug that has already happened.** The frame turns a hang
  into an error and a log line; memory the entry overwrote before it
  faulted stays overwritten, and half-updated tables stay (5.4).
- **Hiding bugs.** A caught fault must stay visible: the log line is not
  budgeted away for the first 8 of a process, the report line carries
  the count, and a `FAULT` line fails a gate run (section 9).
- **A handler that faults** is handled by the stage machine; a handler
  that hangs is not (it calls `hal_log`, `hal_recover`, `RtlUnwind`,
  none of which waits without a limit).
- **Two threads inside after a 10 s takeover** (hal-lock-plan section
  10): a fault of the late one runs `hal_recover` only if it still owns
  the lock (`hal_lock_leave_fault` checks the owner; 5.4's table must
  check `hal_inside()` before `hal_recover` for the `SV_LOCKED` rows).
- **The save area moved into the guard**: the abandon rule compares its
  address; `haltest abandon same` in the gates checks it still works.

## 13. Changes during the implementation (2026-11-14)

What the implementation found that this plan did not say, and what it
changed. Every fact of section 11 was settled; the stop conditions of
section 8 did not arise.

1. **F1 to F7 hold** (sehtest; `haltest fault`; docs/ddi/runtime.md
   section 10). F1, F2: kinds 1-5 reach our frame first on the faulting
   thread; the dispatcher links a frame of its own below ours while the
   handler runs. F3: RtlUnwind and a jump work, and so does the CONTEXT
   variant; the jump variant is the HAL's, as planned. F4: KERNEL32's
   RtlUnwind (0xBFF88388) has no 16-bit thunk (VxDCalls 0x2A0014 and
   0x2A0015 into VWIN32). F5: CreateSurfaceEx of a DX7 texture, which
   arrives without the Win16 lock, faults and is caught beside a second
   process. F6: a handler at 0xB01xxxxx with the record on the
   application's stack is taken. F7: a DestroySurface in DDHELP's cleanup
   thread (`fault arm 8 1 0 1 <DDHELP>` + `ddtest reclaim`) and one inside
   SetDisplayMode (case G) are caught; DllMain and DriverInit run inside
   the frame in every gate.
2. **RtlUnwind keeps only ESP and EBP** (its disassembly: it returns
   through VWIN32's continue service with EBX, ESI, EDI as it had them).
   Called from C it would break GCC's callee-saved registers; it is called
   through `SEH_UNWIND_ASM`, which saves them, with its return label as
   TargetIp (as `__global_unwind2`).
3. **The access-violation record has no address**: its two parameters
   are 0 and ffffffff for reads and writes alike. The log line prints
   them raw (`parameters 0 ffffffff`) instead of `read of <address>`.
4. **`hal_call` stores four words** (e, d, stage, save[0]); the handler
   sets its own bookkeeping (code, ret, did, nested) when the first
   exception arrives. The guard record grew `left` and `level` for the
   handler's second line. The resume path runs `fnclex` before `emms`.
5. **DDHAL_DRIVER_NOTHANDLED is 0, HANDLED 1** (`ddrawi9x.h`): the first
   build had the "answer faulted" value as 1, which is HANDLED. Fixed
   and asserted (`SEH_NOTHANDLED`).
6. **Neither runtime destroys a surface whose creation or DestroySurface
   failed.** Section 5.4 left "a buffer object the faulted CreateSurface
   had allocated" to the VxD's reclaim; it is reclaimed, but the HAL's
   records and `vid_used` stayed for good (28 KB after a DX7 texture, 16
   KB after a D3D8 device's surface, 16 KB after a DestroySurface; the
   leak check failed). The fault answers of CreateSurface (the call's
   list), CreateSurfaceEx (the local and what is attached to it) and
   DestroySurface free what the HAL holds of those surfaces and clear
   their globals; afterwards every leak check passed.
7. **Windows 98 hands a new process the pid of one that has just
   exited.** Victims of consecutive runs had one pid and used up its eight
   full log lines; d3dtest got the pid of the haltest that armed for it
   and was skipped. The log budget and the arming process's skip are
   keyed by the process's VxD slot cookie (`hal_process_key`), not the
   pid.
8. **The injection point sees the guard**: every entry's save area is
   its guard's (also with SehOff), so `hal_seh_test` matches the entry by
   its number and skips a dead context's entries (a fault in their bodies
   cannot come; injected at `hal_enter` it would). A read of 0 does not
   disarm (the victim's own ContextCreate reads the switches); kind 255
   disarms (`haltest fault disarm`).
9. **More entries got victim roles** than section 6 planned: GetDriverInfo
   (d3d8: CreateDevice), WaitForVerticalBlank and GetScanLine (dd),
   ValidateTextureStageState (d3d8: ValidateDevice), Flip and
   GetFlipStatus (`modes`, full screen, no bystander). `ddtest modes`
   does not exist any more; case G is `haltest fault 8 1 0 0 modes` (a
   flip chain alive across SetDisplayMode).
10. **Not reached by any program**: Clear2, Clear, SetRenderTarget
    (the runtimes send clears and targets as DrawPrimitives2 tokens;
    `d3dtest legacy` too), GetDriverState, ContextDestroyAll. DriverInit
    and DllMain cannot be armed before they run (as planned).
    2026-11-17 (`d3dtest entries`, `d3dtest exitlive`; docs/ddi/runtime.md
    sections 5 and 10): GetDriverState is reached by
    `IDirect3DDevice7::GetInfo(4)` and its fault answer is right (GetInfo
    E_FAIL as without the fault, the next calls right);
    ContextDestroyAll is DDHELP's for a DX7 process that exits with its
    device alive, and its answer DDERR_GENERIC left the process's
    contexts in the table (DDHELP does not call again; 32 such slots
    would refuse every ContextCreate): the answer now frees the pid's
    slots and returns DD_OK, as ContextDestroy's (`fault arm 20 1 0 1
    <DDHELP>` + `d3dtest exitlive`: "1 contexts freed", the next process
    with the same pid finds only its own). Clear, Clear2 and
    SetRenderTarget are not reachable at all: every interface from DX3's
    viewport Clear to DX7's SetRenderTarget arrives as DP2 tokens, and
    `SehTest` armed on each fired nothing.
11. **What applications see** (the question of section 11's table): a
    D3D8 device goes on after a failed DrawPrimitives2 (that frame's
    Present D3DERR_DRIVERINTERNALERROR, the next 29 frames right), so
    DDERR_GENERIC stays the answer for entry 25. The full table is in
    docs/ddi/runtime.md section 10.
12. **Case H** (SehOff 1, `haltest fault 25 1`): the screen stopped
    (the clock stayed, a GDI screenshot black), KERNEL32's fault dialog
    existed and was never painted, nvagent and haltest's parent ran on;
    terminating the victim after 60 s freed the HAL lock at once, but
    DirectDraw stayed wedged (DDERR_SURFACEBUSY for every Blt,
    DDERR_NODIRECTDRAWHW for a new CreateSurface). `hmp system_reset`.
    The registry value `SehOff` 1, written seconds before the hang, was
    gone after the reset.
13. **Left open** (`docs/open-points.md` section 2): a faulted
    DestroySurface of a flip-chain member leaves the chain until the next
    chain is created; when the log stage itself faults (kind 7) the first
    line is lost and the second carries no code or EIP. Both closed
    2026-11-15: the DestroySurface fault answer frees a chain member's
    whole chain as the body does (`haltest fault arm 8 1 0 100000` with
    `d3d8test fsaa`: 16 of 16 chains freed by the answer, 0 failures; DX7
    and DirectDraw programs such as ddtest never send DestroySurface for
    chain members, their chains go as "left over"), and the stage-5 line
    carries the code and EIP the log stage saved first (`fault arm 8 7`:
    `the log stage faulted, the fault was c0000005 access violation at eip
    b0104ab8 (nv50hal+4ab8)`).
14. **The cost** (step 6, one boot, quiet host, settings vsync off, frame
    limit none, FSAA application): SehTest kind 9, a million calls of an
    empty entry: 2.04 ns direct, 3.57 ns through `hal_call` without the
    frame, 7.72 ns with it (the frame 4.2 ns; the plan's estimate was 5
    to 10 ns). 3DMark2001 SE default run, alternating: frame 23278, 23263,
    23294 (mean 23278), no frame 23342, 23307, 23333 (mean 23327):
    -0.21 %, inside the criterion's 0.5 %. The frame scored lower in all
    three pairs, so one more pair in the other order: no frame 23261, frame
    23228; lower with the frame in all four pairs, -0.19 % over them. A
    million entries at 4.2 ns are a few ms of a run of minutes, a hundredth
    of that: the 0.2 % is not the frame's measured per-call cost, and six
    plus two runs do not say what it is (open point). `ddtest rate`
    27963 / 28065 flips a second (-0.4 %, the spread within one setting
    4-7 %), `d3d8test present` with vsync off 4417.9 / 4417.7. SehOff
    stays 0 (the frame on) by default.
15. **Unrelated, seen on the way**: once (16:53), the VM stopped in the
    card's option ROM at boot after a graceful restart; a reset did not
    help, a fresh QEMU start did (docs/environment.md section 4.5).

## 14. Steps and commits (2026-11-14, branch `p0-hw-bringup`)

| # | Step | Commit | Check |
| --- | --- | --- | --- |
| 0 | `hal32/seh.h`, `tools/win98/sehtest` | 1fc263e | sehtest and sehtest ctx 0 failures in the VM (F1-F4; section 13 items 1-3) |
| 1 | `hal32/tests/test_seh.c` | f98911e | `make test`; a stage-order mutation fails 12 checks |
| 2 | `guard.c`, `HAL_ENTRY`, the 25 entries, `hal_leave_fault` (5.4), `SehOff`, the map file | 83d1de0 | ddtest 273 lines, d3d8test 341 lines, 0 failures with SehOff 0 and 1 |
| 3 | `SehTest`, `hal_seh_test` kinds 1-7 and 9, `haltest fault`; creations free their surfaces after a fault | 949a4d4 | the first faults: DrawPrimitives2 (Win16 lock) and CreateSurfaceEx of a DX7 texture (none): caught, no hang (F5, F6) |
| 4 | dead contexts, broken recordings, the report line; DestroySurface's answer, the process key, more victim roles | 7bf535e | cases B, C, D, E (section 13) |
| 5 | cases F, G, the role-less entries, F7, H | 8502467 | section 13 items 1, 9-12; the facts in docs/ddi/runtime.md section 10 |
| 6 | the cost | 936ee4f | the means within 0.5 % (-0.21 %); section 13 item 14 |
| 7 | the gates on the final HAL | c685cff | ddtest 273 lines, d3dtest 296, d3dtest legacy 109, d3d8test 341, d3d8test fsaa 144, gammatest 176: 0 failures, no FAULT line; haltest stress 60, sb, abandon same 0 failures; make test, make win98 |
| 8 | documents | this commit | `git grep -n "MinGW C has no"` finds only history and this plan |
