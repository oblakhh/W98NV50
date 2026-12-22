/* SPDX-License-Identifier: MIT */
/*
 * api.h - the nv50core ABI.
 *
 * This is the contract between nv50core.vxd and every ring-3 client
 * (nv50.drv, nv50hal.dll, tools/win98). The same structures are used by
 * the Linux nv50tool against the in-process core, so the Linux tests
 * exercise the real ABI.
 *
 * Rules:
 *   - All structures contain only u32/u64/gpu_addr fields (never enum, int,
 *     long or pointers) and are naturally aligned with explicit padding:
 *     every u64 member sits at an offset multiple of 8, and every struct
 *     that contains a u64 has sizeof a multiple of 8 (structs of u32 only
 *     may be any multiple of 4). Then the layout does not depend on the
 *     compiler's packing, which differs: Open Watcom wcc (16-bit) defaults
 *     to -zp2, wcc386 to -zp8, and MinGW i686 and x86-64 GCC align u64 to 8.
 *     tools/gen/abi_layout.py (make watcom-check) compares all four and
 *     enforces this rule; see docs/toolchain.md.
 *     Pointers are passed as u32 linear addresses (Win9x) in the `*_lin`
 *     fields.
 *   - Every incompatible change bumps NV50CORE_API_VERSION. Clients call
 *     NV50_IOCTL_GET_INFO first and refuse to run on a mismatch.
 *   - New calls are appended; codes are never reused.
 *
 * On Win9x the calls go through DeviceIoControl on the VxD's device
 * handle (\\.\NV50CORE). dwIoControlCode is the NV50_IOCTL_* value,
 * lpInBuffer/lpOutBuffer point at the structures below.
 */
#ifndef NV50CORE_API_H
#define NV50CORE_API_H

#include "nv50core/types.h"

/* 2: explicit padding in nv50_info and nv50_chan_create_out; version 1 laid
 *    them out differently under 16-bit wcc (-zp2) than under the 32-bit
 *    compilers.
 * 3: scanout_status_out.take_line.
 * 4: native modesetting (docs/history/plans/modeset-plan.md M7): nv50_info
 *    names the display path's state and output, mode_set_in takes the scaling
 *    mode, mode_set_out reports the output timing and the picture,
 *    MODE_RELEASE parks the native display for the VBIOS, scanout_status_out
 *    gains the picture rows for GetScanLine under scaling.
 * 5: the native framebuffer no longer starts at VRAM 0 (the VBIOS's VRAM,
 *    rule 6) but at the offset mode_set_out.fb_offset / nv50_info.fb_offset
 *    reports (1 MiB; 0 on the VBE path), and SCANOUT_BASE refuses a start
 *    below it. No layout change; clients that assumed 0 are wrong.
 * 6: the hardware cursor (docs/history/plans/modeset-plan.md M8): CURSOR_SET
 *    converts USER's CURSORSHAPE into the display engine's cursor and
 *    CURSOR_MOVE positions it; nv50_info.curs_lin (was reserved) maps the
 *    cursor channel's user page for clients that move it at interrupt time.
 * 7: the outputs (docs/history/plans/modeset-plan.md M5): mode_set_in.outputs
 *    chooses the TMDS output, the DAC (the analog monitor) or both (clone, one
 *    timing on head 0); mode_set_out.outputs says which came up;
 *    nv50_info gains the outputs the DCB offers, the ones up, the DAC's
 *    DCB index and its load-detect result. Layout change: mode_set_in 20
 *    bytes, mode_set_out 44, nv50_info 128.
 * 8: the driver's settings (docs/history/plans/drivertab-plan.md T0):
 *    SETTINGS_GET and SETTINGS_SET with struct nv50_settings (64 bytes);
 *    THERM_GET/THERM_SET reserved with their structs (T4: not served yet);
 *    NV50_MODE_SETF_ VIEW_ONLY reserved for mode_set_in.flags (T2). Nothing
 *    above changes layout: new calls only, one bump for the track
 *    (vxd_ioctl_sizes and the ABI layout table grow).
 * 9: the display policy (docs/display-policy.md): ports and screens
 *    instead of outputs. MODE_LIST takes the primary port the caller
 *    applies (struct nv50_mode_list_in) and says per mode whether the
 *    primary screen can take it and at which refresh rates (nv50_mode
 *    gains refresh_mask); MODE_SET takes the refresh the user chose and
 *    the policy (primary, secondary, per-port scaling) instead of scale
 *    and outputs, refuses a mode the primary cannot take (NV50_ERR_RANGE)
 *    and reports both heads; the secondary screen runs on head 1 with its
 *    own timing (clone on two display controllers). nv50_info's display
 *    words name ports and heads (disp_screens, disp_heads, disp_primary,
 *    disp_secondary) and gain disp_refresh and curs_heads (the cursor
 *    channel of each head up). New: DISP_PORTS (what is on each port),
 *    DISP_IDENTIFY (a large port number on each screen). The settings
 *    replace output with primary, secondary and scale1/scale2 (scale's
 *    slot is scale1; NONE is CENTRE). Layout change: nv50_info 136 bytes,
 *    nv50_mode 32, mode_set_in 28, mode_set_out 68.
 *    Later in 9, no bump (a flag bit in an existing word, no layout
 *    change, like 5): NV50_BO_FLAG_COMPRESS
 *    (docs/history/plans/fsaa-compression-plan.md C1). A VxD from before
 *    ignores the bit and maps the BO uncompressed, which is correct for every
 *    client: they learn nothing back (bo_alloc_out is unchanged; the VxD's log
 *    names the outcome). Later in 9, no bump (new calls, nothing changes
 *    layout, like CLOCKS_GET): LOG_WRITE and LOG_READ, the VxD's log ring (the
 *    log below). A VxD from before answers ERROR_NOT_SUPPORTED; nv50.drv and
 *    nv50hal.dll then keep writing port 0xE9 as before.
 *    Later in 9, no bump (new calls, nothing changes layout): BO_OWN and
 *    BO_STATS, the buffers of a process that dies without its cleanup
 *    (vxd/design.md "Processes and reclaim"). A VxD from before answers
 *    ERROR_NOT_SUPPORTED; nv50hal.dll then leaves its BOs unowned, as
 *    before.
 *    Later in 9, no bump (new calls, nothing changes layout): GAMMA_SET,
 *    GAMMA_GET and GAMMA_LUT, the display's gamma ramp through the head's
 *    LUT (below). A VxD from before answers ERROR_NOT_SUPPORTED;
 *    nv50.drv then reports no gamma ramp support (no C1_GAMMA_RAMP).
 *    Later in 9, no bump (new calls, a new client type, a reserved word
 *    given a meaning; nothing changes layout;
 *    docs/history/plans/opengl-plan.md 4.4, step G4): NV50_CLIENT_GL;
 *    CHAN_OWN, a channel destroyed when its process dies (BO_STATS' last word,
 *    reserved before, counts channels); SCREEN_GET and SCREEN_SET, the desktop
 *    as nv50.drv reports it and whether the display is Windows'. A VxD from
 *    before answers ERROR_NOT_SUPPORTED for the calls and 0 for the word:
 *    nv50.drv then reports nothing, and nv50gl.dll offers no pixel format (the
 *    system's software OpenGL takes over).
 *    Later in 9, no bump (a reserved word given a meaning in which 0 is the
 *    default, like aniso, fsaa and fps_max): nv50_settings.flags, a bit set
 *    of switches, NV50_FLAG_TAA its first
 *    (docs/history/plans/transparency-aa-plan.md TD9). A VxD from before clamps the
 *    word to 0, so a client reads the switch back off and nothing changes;
 *    a client from before sends back the flags it read (nvset and the tab
 *    change only their own fields of the copy SETTINGS_GET gave them).
 *    Later in 9, no bump (a padding word given a meaning in which 0 is
 *    the default, as above): nv50_info.pci_id, the card's PCI vendor and
 *    device ID (docs/history/plans/8800gt.md section 9). A VxD from before leaves
 *    it 0, and the clients then name the GeForce GTS 250 as before
 *    (core/board.c nv50_board_find). The names by ID moved from this
 *    file's NV50_BOARD_NAME into that table later, with no bump: nothing
 *    that crosses the interface changed.
 * 10: a third port (docs/display-policy.md): ports are 1 to 3, DCB
 *    connectors 0 to 2 (NV50_PORT_MAX). mode_set_in and nv50_settings gain
 *    scale3 at their ends, disp_ports_out has three ports, port_info says
 *    which socket the port is (socket), disp_ports_out.blind names the port
 *    driven blind, which is the one the VBIOS drove at takeover. Layout
 *    change: mode_set_in 32 bytes, nv50_settings 68, port_info 80,
 *    disp_ports_out 264. The registry's values keep their names and
 *    meanings, scale3 is new. */
#define NV50CORE_API_VERSION   10u
#define NV50CORE_DEVICE_NAME   "\\\\.\\NV50CORE"

/* 16-bit callers (nv50.drv) use the VxD's protected-mode API entry instead
 * of DeviceIoControl: INT 2Fh with AX = 1684h, BX = NV50CORE_VXD_ID returns
 * it in ES:DI (0:0 when the VxD is not loaded). Far-call it with
 *   EAX = NV50_IOCTL_* code
 *   ECX = 16:16 pointer to the code's in struct (0 if it has none)
 *   EDX = 16:16 pointer to the code's out struct (0 if it has none)
 * The structs are the ones below, with their api.h sizes. On return EAX is
 * 0 or a Win32 error code (as GetLastError after DeviceIoControl), and the
 * carry flag is set when EAX is not 0. 0x4E35 is free in RBIL's VxD id
 * table (02642). */
#define NV50CORE_VXD_ID        0x4E35u

/* ---------------------------------------------------------------- codes */
enum nv50_ioctl {
    NV50_IOCTL_GET_INFO      = 0x0001,
    NV50_IOCTL_BO_ALLOC      = 0x0010,
    NV50_IOCTL_BO_FREE       = 0x0011,
    NV50_IOCTL_BO_OWN        = 0x0012,   /* API 9 (no bump): the BO is a Win32 process's, freed when it dies */
    NV50_IOCTL_BO_STATS      = 0x0013,   /* API 9 (no bump): BOs and KiB, owned, waiting, reclaimed */
    NV50_IOCTL_CHAN_CREATE   = 0x0020,
    NV50_IOCTL_CHAN_DESTROY  = 0x0021,
    NV50_IOCTL_CHAN_OWN      = 0x0022,   /* API 9 (no bump): the channel is a Win32 process's, destroyed when it dies */
    NV50_IOCTL_FENCE_WAIT    = 0x0030,
    NV50_IOCTL_SUBMIT        = 0x0031,   /* debug path only */
    NV50_IOCTL_MODE_LIST     = 0x0040,
    NV50_IOCTL_MODE_SET      = 0x0041,
    NV50_IOCTL_SCANOUT_BASE  = 0x0042,
    NV50_IOCTL_SCANOUT_STATUS = 0x0043,
    NV50_IOCTL_PALETTE_SET   = 0x0044,
    NV50_IOCTL_MODE_RELEASE  = 0x0045,   /* API 4: park the native display for the VBIOS */
    NV50_IOCTL_CURSOR_SET    = 0x0046,   /* API 6: the hardware cursor's shape (native modes only) */
    NV50_IOCTL_CURSOR_MOVE   = 0x0047,   /* API 6: its position, for clients without the user page */
    NV50_IOCTL_DISP_PORTS    = 0x0048,   /* API 9: the screens on the ports, what each head drives */
    NV50_IOCTL_DISP_IDENTIFY = 0x0049,   /* API 9: a large port number on each screen, or the desktop again */
    NV50_IOCTL_GAMMA_SET     = 0x004A,   /* API 9 (no bump): the gamma ramp (struct nv50_gamma) */
    NV50_IOCTL_GAMMA_GET     = 0x004B,   /* API 9 (no bump): the ramp as set, and where it applies */
    NV50_IOCTL_GAMMA_LUT     = 0x004C,   /* API 9 (no bump): the heads' armed LUT methods and the table they read */
    NV50_IOCTL_SCREEN_GET    = 0x004D,   /* API 9 (no bump): the desktop as reported, and whether the display is Windows' */
    NV50_IOCTL_SCREEN_SET    = 0x004E,   /* API 9 (no bump): nv50.drv's report around every mode set, at screen switches */
    NV50_IOCTL_DISP_RESCAN   = 0x004F,   /* API 9 (no bump): look at the ports again (a screen plugged in or pulled) */
    NV50_IOCTL_SETTINGS_GET  = 0x0050,   /* API 8: the driver's settings (struct nv50_settings) */
    NV50_IOCTL_SETTINGS_SET  = 0x0051,   /* API 8: replace them (clamped) */
    NV50_IOCTL_THERM_GET     = 0x0052,   /* API 8 (served since T4): the fan's state */
    NV50_IOCTL_THERM_SET     = 0x0053,   /* API 8 (served since T4): the fan's mode now, not stored */
    NV50_IOCTL_CLOCKS_GET    = 0x0054,   /* the GPU's clocks as the PLLs are set (struct nv50_clocks; read only) */
    NV50_IOCTL_LOG_WRITE     = 0x0060,   /* API 9 (no bump): lines into the VxD's log ring; where to log */
    NV50_IOCTL_LOG_READ      = 0x0061,   /* API 9 (no bump): the ring's text from a position (DeviceIoControl only) */
    NV50_IOCTL_REG_PEEK      = 0x00F0,   /* read-only, every build */
    NV50_IOCTL_REG_POKE      = 0x00F1    /* debug builds only */
};

/* ---------------------------------------------------------------- errors */
enum nv50_status {
    NV50_OK             = 0,
    NV50_ERR_VERSION    = 1,   /* client built against a different api.h */
    NV50_ERR_INVAL      = 2,   /* bad argument */
    NV50_ERR_NOMEM      = 3,   /* VRAM or system memory exhausted */
    NV50_ERR_NOCHAN     = 4,   /* no free channel */
    NV50_ERR_TIMEOUT    = 5,   /* fence wait timed out; hang diagnostics logged */
    NV50_ERR_HW         = 6,   /* device not initialised or faulted */
    NV50_ERR_BUSY       = 7,   /* resource still referenced by the GPU */
    NV50_ERR_UNSUPP     = 8,   /* valid request, not implemented in this build */
    NV50_ERR_DEBUGONLY  = 9,   /* REG_PEEK/POKE on a release build */
    NV50_ERR_RANGE      = 10   /* API 9: the primary screen cannot take this mode (its EDID's limits,
                                * or the no-EDID cap): nothing was touched (Win32 ERROR_INVALID_DATA) */
};

/* ---------------------------------------------------------------- GET_INFO */
struct nv50_info {
    u32 api_version;        /* NV50CORE_API_VERSION of the core */
    u32 core_flags;         /* NV50_COREF_* */
    u32 chipset;            /* PMC_BOOT_0 >> 20 & 0x1ff, 0x92 for G92 */
    u32 boot0;              /* raw PMC_BOOT_0 */
    u64 vram_size;          /* total VRAM in bytes */
    u64 vram_usable;        /* after VBIOS head/tail reservations */
    u32 bar1_size;          /* CPU-visible VRAM window in bytes */
    u32 bar1_lin;           /* linear address of the BAR1 mapping, ring-3 readable */
    u64 va_user_base;       /* GPU VA range handed to clients */
    u64 va_user_size;
    u32 fb_offset;          /* VRAM offset of the desktop framebuffer's start: 0 on
                             * the VBE path, 1 MiB after a native MODE_SET (API 5;
                             * the same value as mode_set_out.fb_offset). The CPU
                             * sees it at bar1_lin + fb_offset, the GPU at fb_gpu +
                             * fb_offset; SCANOUT_BASE takes offsets from here up. */
    u32 fb_pitch;
    u32 fb_width, fb_height, fb_bpp;
    u32 pci_id;             /* PCI config dword 0: vendor 0x10de in bits 15:0, the device ID in
                             * 31:16 (core/board.c), read at open. Was pad0, the explicit
                             * padding that puts fb_gpu at 80 under every compiler: 0 from a
                             * VxD before (api 9, no bump) */
    gpu_addr fb_gpu;        /* GPU VA of VRAM 0 as the scanout window, for 2D
                             * clients drawing on the visible framebuffer (the
                             * window covers fb_offset + fb_pitch * fb_height);
                             * 0 until the engines are initialised. Was reserved
                             * space in version 2's first layout: compatible. */
    u32 fb_gpu_size;        /* bytes of VRAM from 0 mapped at fb_gpu (at least the
                             * scanout; the rest past the visible screen is free
                             * for the display driver's off-screen use, e.g.
                             * SaveScreenBitmap). 0 while fb_gpu is 0. Was
                             * reserved space: compatible. */
    u32 disp_state;         /* NV50_DISPS_*: the native display path (API 4; was reserved) */
    u32 disp_outp;          /* DCB index of the output it drives, 0xffffffff when none */
    u32 disp_out_width;     /* the sink's timing the desktop is scaled onto (0 unknown) */
    u32 disp_out_height;
    u32 curs_lin;           /* API 6: linear address of the cursor channel's 4 KiB user
                             * page (ring-3 writable, see NV50_CURS_*) while a native
                             * mode is up with the hardware cursor available; 0
                             * otherwise (the VBE path, after MODE_RELEASE, before
                             * MODE_SET). Was reserved. */
    u32 disp_screens;       /* API 9 (was disp_outputs): bit p - 1 set when port p (1 to 3) has a
                             * screen (EDID, or the DAC load detect); 0 before the probe */
    u32 disp_heads;         /* API 9 (was disp_outputs_up): bit h set while head h shows the
                             * desktop (0 the primary, 1 the secondary) */
    u32 disp_primary;       /* API 9: the port head 0 drives (1 to 3), 0 none */
    u32 disp_secondary;     /* API 9: the port head 1 drives, 0 none */
    u32 disp_refresh;       /* API 9: the primary's refresh in Hz, 0 none */
    u32 curs_heads;         /* API 9: cursor pages to write: head h's is curs_lin + h * 0x1000 for
                             * h < curs_heads (1 or 2; the secondary's channel follows the
                             * primary's, BAR0 0x648000); 0 when curs_lin is 0 */
};

/* The device ID in nv50_info.pci_id's bits 31:16. The boards by ID, their
 * names for what users and applications see (the log, the GeForce tab,
 * GL_RENDERER) and whether the driver is confirmed on them are the table
 * in core/board.c, which each binary compiles in: no ABI. */
#define NV50_PCI_DEVICE(pci_id) ((u32)(pci_id) >> 16)

/* Ports and screens (API 9, docs/display-policy.md). Port 1 is the card's
 * DCB connector 0, port 2 connector 1, port 3 connector 2 (API 10); each
 * has an analog (DAC) or a digital (TMDS) DCB entry or both (a DVI-I
 * socket), and a port the board does not have has neither (port_info
 * dcb_dac and dcb_tmds 0xffffffff). The probe reads each port's EDID over
 * its DDC lines (shared by both entries) and takes the signal type from it
 * (byte 20 bit 7); without an EDID the DAC load detect may still find an
 * analog screen. The primary screen is the only one, or with more the port
 * mode_set_in.primary names when it has one, else the lowest port with
 * one; head 0 drives it. The secondary (mode_set_in.secondary on, a second
 * screen, a timing that fits) is the lowest other port with a screen, on
 * head 1 with its own timing; a third screen stays dark. With no screen
 * found at all, the port the VBIOS drove at takeover (else port 1) is
 * driven blind: all its signals at the no-EDID cap. */
#define NV50_PORT_MAX        3u          /* API 10: ports 1 .. 3 */
#define NV50_SCREEN_NONE     0u          /* nothing found on the port */
#define NV50_SCREEN_ANALOG   1u          /* an analog screen (EDID input analog, or no EDID and load seen) */
#define NV50_SCREEN_DIGITAL  2u          /* a digital screen (EDID input digital) */

/* why the secondary is not up (mode_set_out.sec_why, disp_ports_out) */
#define NV50_SEC_UP          0u          /* head 1 shows the desktop on it */
#define NV50_SEC_OFF         1u          /* the setting is off */
#define NV50_SEC_NOSCREEN    2u          /* no second screen */
#define NV50_SEC_NOFIT       3u          /* no timing inside its capabilities fits the desktop mode */
#define NV50_SEC_FAILED      4u          /* head 1 did not come up (logged); the primary is up */
#define NV50_SEC_NOTSET      5u          /* no native mode set yet */

/* port_info.load: nouveau's DAC load detection, run once at the probe on
 * a DAC no head drives (never a condition for enabling it) */
#define NV50_DACLOAD_NOTRUN   0xffffffffu   /* no DAC output, or a head was driving the DAC at probe time */
#define NV50_DACLOAD_NORESULT 0xfffffffeu   /* the test did not complete */
                                            /* else bits 2:0: a termination seen on R, G, B (0: no monitor) */

#define NV50_COREF_DEBUG        (1u << 0)   /* REG_PEEK/POKE and SUBMIT validation available */
#define NV50_COREF_NATIVE_DISP  (1u << 1)   /* MODE_LIST/MODE_SET set modes natively (the probe
                                             * found the ROM and the ports); else the VBE path */
#define NV50_COREF_SYSMEM       (1u << 2)   /* NV50_BO_DOMAIN_SYSMEM allocations work */

/* nv50_info.disp_state */
#define NV50_DISPS_OFF          0u  /* not probed yet (MODE_LIST probes) */
#define NV50_DISPS_AVAIL        1u  /* probed: ROM, DCB and an output found; no mode set yet */
#define NV50_DISPS_UP           2u  /* the display engine is ours and a native mode is up */
#define NV50_DISPS_RELEASED     3u  /* parked for the VBIOS (MODE_RELEASE); the next MODE_SET re-initialises */
#define NV50_DISPS_FAILED       4u  /* the probe or the engine init failed: the VBE path stays (logged) */

/* ---------------------------------------------------------------- buffers */
enum nv50_bo_domain {
    NV50_BO_DOMAIN_VRAM   = 1,
    NV50_BO_DOMAIN_SYSMEM = 2    /* pinned, IOMMU/GART mapped; NV50_COREF_SYSMEM */
};

enum nv50_bo_layout {
    NV50_BO_LAYOUT_PITCH  = 0,   /* linear, CPU friendly */
    NV50_BO_LAYOUT_BLOCK  = 1    /* block-linear (tiled); tile_mode below */
};

#define NV50_BO_FLAG_CPU_MAP    (1u << 0)  /* return a linear address in cpu_lin */
#define NV50_BO_FLAG_ZERO       (1u << 1)  /* clear on allocation (slow, debug) */
#define NV50_BO_FLAG_CONTIG     (1u << 2)  /* physically contiguous sysmem (scanout) */
/* API 9: compressed PTEs (tag RAM cells, core/comptag.c) for a kind that
 * has a compressed form: today the multisampled colour kinds 0x78, 0x79,
 * 0x7c, 0x7d (SINGLE). VRAM, 64 KiB and more, without CPU_MAP and ZERO
 * (a CPU view would be the raw sectors): anything else is
 * NV50_ERR_INVAL. No free tag cells: the BO is mapped uncompressed and
 * the VxD logs it. Tags are not cleared: the GPU must write the whole BO
 * before reading it (a clear or a full-surface fill). */
#define NV50_BO_FLAG_COMPRESS   (1u << 3)

struct nv50_bo_alloc_in {
    u64 size;
    u32 align;              /* bytes, power of two, 0 = default (4 KB) */
    u32 domain;             /* enum nv50_bo_domain */
    u32 layout;             /* enum nv50_bo_layout */
    u32 tile_mode;          /* NV50 tile mode for BLOCK: 0..7 per Mesa nv50 (tile height = 4 << mode lines) */
    u32 memtype;            /* NV50 PTE storage type; 0 = linear, see hw/nv50_mmu.h */
    u32 flags;              /* NV50_BO_FLAG_* */
};

struct nv50_bo_alloc_out {
    u32 handle;             /* opaque, non-zero */
    u32 cpu_lin;            /* linear address if CPU_MAP, else 0 */
    gpu_addr gpu;           /* GPU virtual address */
    u64 size;               /* actual size after alignment */
    u64 vram_offset;        /* physical VRAM offset (VRAM domain) for scanout/BAR1 math */
};

struct nv50_bo_free_in {
    u32 handle;
    u32 chan;               /* channel whose fence gates the free, 0 = none */
    u32 fence_seq;          /* free once this sequence has passed */
};

/* BO_OWN (API 9, no bump): a client BO without an owner now belongs to
 * the Win32 process `pid`, the caller's own GetCurrentProcessId(). When
 * Windows destroys that process (the VxD's Destroy_Process message) with
 * the BO still allocated, the VxD frees it, once the GPU has nothing
 * queued that could use it (every channel fetched and drained, PGRAPH not
 * busy) and the display does not scan out of it. Only for a BO nothing
 * but that process uses (nv50hal.dll: a surface's memory, its shadows,
 * texture copies; never the HAL's shared buffers, nv50.drv's or a
 * channel's). Refused with ERROR_INVALID_PARAMETER, the BO staying
 * unowned (freed by BO_FREE only, as before): a pid the VxD did not see
 * created (Create_Process; a dynamically loaded VxD misses the processes
 * before it) or saw destroyed, a handle that is not a client BO, a BO
 * with an owner. A late BO_FREE of a reclaimed BO answers
 * ERROR_INVALID_PARAMETER (handles are never reused). A VxD from before
 * answers ERROR_NOT_SUPPORTED. */
struct nv50_bo_own_in {
    u32 handle;
    u32 pid;
};

/* BO_STATS (API 9, no bump): the VxD's buffer objects now. Sizes in KiB,
 * each BO rounded up. Asking also frees what waits, if the GPU is idle
 * (ddtest's reclaim check polls it), channels of destroyed processes
 * (CHAN_OWN) first. */
struct nv50_bo_stats_out {
    u32 count, kb;          /* every BO, the core's own included */
    u32 owned, owned_kb;    /* with a live owner (BO_OWN) */
    u32 waiting, waiting_kb; /* of destroyed processes, not freed yet (the GPU or the display could use them) */
    u32 reclaimed, reclaimed_kb; /* freed after their process was destroyed, since the VxD loaded */
    u32 processes;          /* Win32 processes the VxD saw created and not yet destroyed */
    u32 channels;           /* channels that exist now, those of destroyed processes still waiting
                             * included (API 9, was reserved: 0 from a VxD before CHAN_OWN) */
};

/* ---------------------------------------------------------------- channels */
enum nv50_client_type {
    NV50_CLIENT_GDI   = 1,  /* nv50.drv */
    NV50_CLIENT_D3D   = 2,  /* one per Direct3D context */
    NV50_CLIENT_TOOL  = 3,  /* nv50tool, tests */
    NV50_CLIENT_DDRAW = 4,  /* nv50hal.dll's DirectDraw channel, one for all processes */
    NV50_CLIENT_GL    = 5   /* API 9 (no bump): nv50gl.dll, one per process that uses OpenGL (CHAN_OWN) */
};

/* Subchannel assignments every client agrees on; see pushbuf/nv50_classes.h */
#define NV50_SUBCH_M2MF   0
#define NV50_SUBCH_2D     1
#define NV50_SUBCH_3D     2
#define NV50_SUBCH_COMPUTE 3

struct nv50_chan_create_in {
    u32 client_type;        /* enum nv50_client_type */
    u32 pb_size;            /* pushbuffer bytes, 0 = default (256 KB) */
    u32 ib_entries;         /* IB ring entries, 0 = default (512) */
};

struct nv50_chan_create_out {
    u32 chan;               /* channel id, non-zero */
    u32 pb_lin;             /* pushbuffer, CPU writable */
    gpu_addr pb_gpu;
    u32 pb_size;
    u32 ib_lin;             /* IB ring, CPU writable, 8 bytes per entry */
    gpu_addr ib_gpu;
    u32 ib_entries;
    u32 ctrl_lin;           /* this channel's control page (IB_PUT/GET at NV50_CHAN_IB_PUT) */
    u32 fence_lin;          /* 4 KB fence page; u32 at offset 0 is the sequence */
    u32 pad0;               /* explicit: fence_gpu at 48 under every compiler */
    gpu_addr fence_gpu;
    u32 ramht_lin;          /* debug only; 0 in release */
    u32 pad1;               /* explicit: sizeof 64 under every compiler */
};

/* CHAN_DESTROY (API 9, no bump for the wait): the channel's work, kicked
 * before the call, is waited for up to 200 ms (everything fetched and
 * PGRAPH not busy); a channel whose work is not done by then is handed to
 * the core's reclaim and the call answers success at once: that work may
 * still run, and the channel is destroyed once the GPU is idle on it, 10 s
 * later at the latest (core/include/nv50core/core.h NV50_CHAN_DESTROY_MSEC).
 * Wait for your own fences before freeing the buffers that work uses. */
struct nv50_chan_destroy_in {
    u32 chan;
};

/* CHAN_OWN (API 9, no bump; docs/history/plans/opengl-plan.md 4.3): a channel
 * without an owner now belongs to the Win32 process `pid`, the caller's
 * own GetCurrentProcessId(), as BO_OWN hands over a BO. When Windows
 * destroys that process (Destroy_Process) with the channel still there,
 * the VxD destroys it once the GPU is idle on it: everything kicked on it
 * fetched and nothing of it left in PFIFO's cache (or the core stopped it
 * after a fault, when it fetches nothing more), and PGRAPH not busy, twice
 * 2 ms apart. Words written and not kicked (a process that died inside a
 * frame) are never run. The process's BOs (BO_OWN) are freed after the
 * channel: they wait while it waits. The VxD tries for up to 200 ms at the
 * Destroy_Process, then again at every CHAN_CREATE, BO_ALLOC and BO_STATS;
 * a channel still not idle when the first wait ends is logged with the
 * hang state and keeps its slot until it drains (nothing kills it). Only
 * for a channel no other process uses (nv50gl.dll's); refused with
 * ERROR_INVALID_PARAMETER, the channel staying unowned: the shared ones
 * (NV50_CLIENT_GDI, NV50_CLIENT_DDRAW), a pid the VxD did not see created
 * or saw destroyed (as BO_OWN), a channel that does not exist or has an
 * owner. CHAN_DESTROY of an owned channel is the process's own cleanup,
 * as before; of one whose process is destroyed (or that an earlier
 * CHAN_DESTROY handed to the reclaim) it answers ERROR_INVALID_PARAMETER:
 * channel ids are reused, and the reclaim's channel goes when the GPU is
 * idle on it. A VxD from before answers ERROR_NOT_SUPPORTED. */
struct nv50_chan_own_in {
    u32 chan;
    u32 pid;
};

/* Offsets within the channel control page (ctrl_lin). */
#define NV50_CHAN_IB_PUT   0x8c
#define NV50_CHAN_IB_GET   0x88

/* ---------------------------------------------------------------- fences */
struct nv50_fence_wait_in {
    u32 chan;
    u32 seq;
    u32 timeout_ms;         /* 0 = poll once */
};

struct nv50_fence_wait_out {
    u32 status;             /* NV50_OK or NV50_ERR_TIMEOUT */
    u32 current_seq;
};

/* Debug submit: validates the IB range before kicking. */
struct nv50_submit_in {
    u32 chan;
    u32 ib_first;           /* first IB entry index */
    u32 ib_count;
};

struct nv50_submit_out {
    u32 fence_seq;
};

/* ---------------------------------------------------------------- modes
 * MODE_LIST: the desktop modes. Native (NV50_COREF_NATIVE_DISP): a fixed
 * table (640x480 .. 1920x1200 at 8/16/32 bpp, core/disp/native.c); the
 * first MODE_LIST probes (ROM, DCB, the ports' EDIDs, the DAC load
 * detect; NV50_ERR_UNSUPP when it fails: then the caller's VBE path
 * stays). API 9: each mode says whether the primary screen (chosen with
 * in->primary as MODE_SET would) can take it (NV50_MODEF_FITS) and at
 * which refresh rates (refresh_mask over NV50_REFRESH_RATE(i); refresh is
 * the rate MODE_SET takes for refresh 0). A digital screen is always
 * driven at its preferred timing with the desktop scaled into it: every
 * size fits, at that timing's rate. An analog screen gets the mode's own
 * timing (DMT, else GTF) at a rate inside its EDID's range limits or a
 * listed mode; without an EDID up to 1024x768 at 60 Hz. */
struct nv50_mode_list_in {
    u32 primary;            /* the primary port with more than one screen (1 to 3; 0 = 1) */
    u32 reserved;           /* 0 */
};

struct nv50_mode {
    u32 id;                 /* VBE mode number, or the table index when native */
    u32 width, height, bpp;
    u32 pitch;              /* native: a 256-byte multiple (the core surface's pitch) */
    u32 refresh;            /* Hz, 0 = BIOS default; native: the primary's rate for MODE_SET refresh 0 */
    u32 flags;              /* NV50_MODEF_* */
    u32 refresh_mask;       /* API 9, native: bit i = the primary can take NV50_REFRESH_RATE(i) */
};

#define NV50_MODEF_LFB       (1u << 0)
#define NV50_MODEF_PALETTE   (1u << 1)   /* 8 bpp, DAC (native: LUT) programmable */
#define NV50_MODEF_NATIVE    (1u << 2)   /* set through the native display path */
#define NV50_MODEF_FITS      (1u << 3)   /* API 9: the primary screen can take it (else MODE_SET answers
                                          * NV50_ERR_RANGE and the display driver starts in 640x480) */

/* The refresh rates offered for an analog primary (refresh_mask bits) */
#define NV50_REFRESH_N       9u
#define NV50_REFRESH_RATE(i) ((i) == 0 ? 56u : (i) == 1 ? 60u : (i) == 2 ? 65u : (i) == 3 ? 70u : (i) == 4 ? 72u : \
                              (i) == 5 ? 75u : (i) == 6 ? 85u : (i) == 7 ? 100u : (i) == 8 ? 120u : 0u)
#define NV50_REFRESH_OPTIMAL 0xffffffffu /* mode_set_in.refresh: the rate the primary's EDID prefers (its
                                          * preferred timing's, or the highest it takes below that; the
                                          * highest it takes without one); the secondary always gets it */

#define NV50_MODE_LIST_MAX   64

struct nv50_mode_list_out {
    u32 count;
    struct nv50_mode modes[NV50_MODE_LIST_MAX];
};

/* Scaling of the desktop onto a digital screen's timing (native only;
 * enum nv50_disp_scale in core/disp/disp.h has the same values). Per port
 * (API 9); analog screens never scale (they get the mode's own timing). */
#define NV50_SCALE_NONE      0u  /* = CENTRE (API 9 stores CENTRE) */
#define NV50_SCALE_CENTRE    1u  /* 1:1, centred in a black border (a larger desktop is scaled down); the default */
#define NV50_SCALE_FULL      2u  /* stretched to the whole output */
#define NV50_SCALE_ASPECT    3u  /* proportions kept: pillar/letterbox */

/* MODE_SET native: the framebuffer lies inside the scanout window the
 * drivers use today (GET_INFO fb_gpu, BAR1 offset 0) but starts at
 * fb_offset (1 MiB, API 5: the first 256 KB of VRAM are the VBIOS's, rule
 * 6), with the table's pitch; the caller must place the screen at that
 * offset (selector base, 2D surface, flip chains) and may use the window
 * from there to fb_gpu_size. The first native set initialises the display
 * engine (the VBIOS handover) and a set after MODE_RELEASE initialises it
 * again. The call returns when the mode is up (it polls the supervisor
 * with interrupts on; up to a few seconds on failure, logged). Errors:
 * NV50_ERR_INVAL (id, scale, or an output the DCB does not offer),
 * NV50_ERR_NOMEM (the mode does not fit the window from fb_offset),
 * NV50_ERR_HW / NV50_ERR_TIMEOUT (the engine; state logged).
 *
 * The policy (API 9, docs/display-policy.md): head 0 drives the primary
 * screen (the only one, or with more the port `primary` names): a digital
 * screen at its EDID preferred timing with the desktop scaled in by the
 * port's scaling, an analog one at the desktop mode's own timing at
 * `refresh` (or the nearest rate below it that fits; 0 = 60 Hz when it
 * fits, NV50_REFRESH_OPTIMAL = the EDID's rate, as above). NV50_ERR_RANGE when the
 * primary cannot take the mode at all (nothing touched; MODE_LIST's
 * NV50_MODEF_FITS said so). With `secondary` on and a second screen, head
 * 1 shows the same framebuffer on it with its own timing (a digital
 * screen its preferred, scaled; an analog one the mode at the EDID's
 * rate as for NV50_REFRESH_OPTIMAL) unless nothing fits (sec_why says). */
struct nv50_mode_set_in {
    u32 id;
    u32 refresh;            /* API 9: Hz the user chose, 0 the default, NV50_REFRESH_OPTIMAL the EDID's */
    u32 flags;              /* 0 (reserved) */
    u32 primary;            /* API 9: the primary port with more than one screen: 1 to 3 (0 = 1) */
    u32 secondary;          /* API 9: NV50_SECONDARY_ON shows the desktop on the second screen too */
    u32 scale1, scale2;     /* API 9: NV50_SCALE_* of port 1 and port 2 (digital screens) */
    u32 scale3;             /* API 10: port 3's */
};

struct nv50_mode_set_out {
    u32 fb_offset;
    u32 fb_pitch;
    u32 width, height, bpp; /* the mode set (API 4) */
    u32 flags;              /* NV50_MODEF_* of the mode set */
    u32 out_width, out_height;      /* native: the primary's timing; else the mode */
    u32 view_width, view_height;    /* native: the picture on that timing (scaling); else the mode */
    u32 primary;            /* API 9: the port head 0 drives (1 to 3); 0 on the VBE path */
    u32 refresh;            /* API 9: the primary's refresh, Hz */
    u32 secondary;          /* API 9: the port head 1 drives, 0 none */
    u32 sec_why;            /* NV50_SEC_* */
    u32 sec_width, sec_height, sec_refresh;     /* head 1's timing (0 when off) */
};

/* MODE_RELEASE (API 4): the native display is parked so the VBIOS can
 * drive the card again (a full-screen DOS box, INT 10h text mode at
 * Disable, shutdown). With every policy the engine's interrupts go off
 * and nothing of it is touched again until the next MODE_SET (the VBIOS
 * takes the channel itself and polls INTR_1 bit 8 for its own handover;
 * docs/history/hardware-2026-12-13.md 2026-11-08); the policy decides the rest
 * (docs/history/plans/modeset-plan.md M7):
 *   LEAVE  the channel keeps running (the default: the VBIOS deactivates
 *          and re-initialises it itself; our deactivation made its INT
 *          10h fail to light the output at shutdown)
 *   FINI   the core channel deactivated and the engine finished as a
 *          driver unload does (nouveau's fini; the picture goes)
 *   FULL   FINI, then EVO handed back to the VBIOS (0x6194e8 bit 0 set
 *          again, 0x610010 as found) so its INT 10h finds the state it left
 * No-op (NV50_OK) when nothing is up. The next MODE_SET finishes the
 * stale state quietly and initialises the engine again; GET_INFO
 * fb_offset reads 0 from the release to that set. */
struct nv50_mode_release_in {
    u32 reason;             /* NV50_RELEASE_*, for the log */
    u32 policy;             /* NV50_PARK_* */
};

#define NV50_RELEASE_SWITCH  1u  /* screen switch: a full-screen DOS box */
#define NV50_RELEASE_DISABLE 2u  /* Disable: text mode, shutdown, driver change */
#define NV50_RELEASE_OTHER   3u

#define NV50_PARK_DEFAULT    0u  /* the core's default (LEAVE) */
#define NV50_PARK_FULL       1u
#define NV50_PARK_LEAVE      2u
#define NV50_PARK_FINI       3u

/* SCANOUT_BASE moves the start of the picture the head shows. The start
 * must lie in the scanout window from the framebuffer's base, [fb_offset,
 * fb_gpu_size) (API 5), and be 4-byte aligned (256-byte aligned in a
 * native mode: HEAD_SET_OFFSET, on both heads with one UPDATE, API 9);
 * wait_vblank must
 * be 0 (the caller times the write with SCANOUT_STATUS: the display takes
 * the new start when the raster line next reaches take_line). Native: the
 * offset is pushed with an UPDATE to the core channel and the display
 * takes it at the next vertical blank. */
struct nv50_scanout_base_in {
    u32 vram_offset;
    u32 wait_vblank;
};

/* PALETTE_SET: DAC entries first .. first + count - 1 (first + count <=
 * 256), each 0x00RRGGBB with 8 bits per colour; the DAC of the VBE modes
 * keeps the top 6. Native 8 bpp modes: the head's 256-entry LUT, all 8
 * bits, taken at the next vertical blank. */
struct nv50_palette_set_in {
    u32 first;
    u32 count;
    u32 rgb[256];
};

/* SCANOUT_STATUS: where the head showing the desktop is in its frame. In
 * a native mode the frame is the sink's timing (1125 lines for 1080p),
 * not the desktop's: the desktop occupies pic_lines of the active lines
 * from pic_first (centred by the scaler) and maps onto its own src_lines.
 * GetScanLine reports (line - pic_first) * src_lines / pic_lines, clamped;
 * the blank test uses active_first/active_end. The VBE path reports
 * pic_first = active_first, pic_lines = src_lines = the active lines. */
struct nv50_scanout_status_out {
    u32 head;
    u32 line;               /* raster line, 0 .. total - 1 */
    u32 total;              /* lines per frame */
    u32 active_first;       /* first visible line (vertical blank has ended) */
    u32 active_end;         /* first line of vertical blank */
    u32 sync_end;           /* vertical sync is lines 0 .. sync_end - 1 */
    u32 base;               /* scanout start, byte offset in VRAM (native: the last one set) */
    u32 frame_us;           /* one frame, from the pixel clock and the totals (0 = unknown) */
    u32 take_line;          /* the display takes a new start when line reaches this (API 3) */
    u32 pic_first;          /* first raster line of the desktop's picture (API 4) */
    u32 pic_lines;          /* raster lines the picture covers */
    u32 src_lines;          /* desktop lines (the mode's height) */
};

/* ---------------------------------------------------------------- cursor (API 6)
 * The display engine's hardware cursor on the head that shows the desktop
 * (native modes only; on the VBE path every call answers NV50_ERR_UNSUPP
 * and the display driver keeps its software cursor). CURSOR_SET takes the
 * shape as USER hands it to the display driver's SetCursor (the DDK
 * CURSORSHAPE: xHotSpot, yHotSpot, cx, cy, cbWidth, Planes, BitsPixel, then
 * the AND mask, 1 bpp with cbWidth bytes per row, then the XOR mask: 1 bpp
 * with the same row size, or for a colour cursor (C1_COLORCURSOR) the
 * screen's depth with packed rows of (cx * BitsPixel + 7) / 8 bytes) and
 * converts it into the engine's 64x64 A8R8G8B8 image:
 *   AND 1, XOR 0 (colour 0)   transparent
 *   AND 0                     opaque: black, white, or the colour
 *   AND 1, XOR 1 (colour != 0) inverts the screen (the I-beam, the cross)
 * The engine's XOR composition is that model pixel for pixel (measured,
 * core/disp/curs.c, docs/history/hardware-2026-12-13.md 2026-11-08 M8): every shape up to 64x64 is
 * shown by the hardware. A larger one is not: the call answers
 * NV50_CURSOR_SOFT with the hardware cursor off, and the caller draws that
 * shape itself (the DIB engine) until the next CURSOR_SET; so does a shape
 * set while the cursor channel is not up. The engine composes the cursor
 * before the scaler, in desktop pixels, and after the LUT: positions are
 * desktop coordinates in every mode and depth, and the picture is scaled
 * with the desktop. The image is taken at the next vertical blank; the
 * shape is kept across mode sets and releases (shown again by the next
 * MODE_SET). */
struct nv50_cursor_set_in {
    u32 flags;              /* NV50_CURSORF_* */
    u32 hot_x, hot_y;       /* the hot spot inside the shape (CURSORSHAPE xHotSpot/yHotSpot) */
    u32 width, height;      /* cx, cy: 1..64 */
    u32 and_pitch;          /* cbWidth: bytes per row of the AND mask (and of a 1 bpp XOR mask) */
    u32 xor_bpp;            /* BitsPixel: 1, or 8/16/32 for a colour cursor (the screen's depth) */
    u32 bits_lin;           /* linear address of the masks (the bytes after the CURSORSHAPE header) */
    u32 bits_size;          /* bytes there: at least and_pitch * height + the XOR mask */
};

#define NV50_CURSORF_HIDE   (1u << 0)   /* SetCursor(NULL): the hardware cursor goes off; the other fields are ignored */

struct nv50_cursor_set_out {
    u32 mode;               /* NV50_CURSOR_* */
    u32 comp;               /* NV50_CURSOR_COMP_* used (HW) */
    u32 size;               /* 64 (HW): the engine's image size; the shape sits at its top-left */
    u32 reason;             /* NV50_CURSOR_WHY_* (SOFT) */
};

#define NV50_CURSOR_OFF     0u  /* hidden (HIDE, or an all-transparent shape) */
#define NV50_CURSOR_HW      1u  /* shown by the display engine; the caller draws nothing */
#define NV50_CURSOR_SOFT    2u  /* not representable: the hardware cursor is off, the caller draws the shape */

#define NV50_CURSOR_COMP_ALPHA    0u    /* HEAD_SET_CONTROL_CURSOR COMPOSITION_ALPHA_BLEND */
#define NV50_CURSOR_COMP_PREMULT  1u
#define NV50_CURSOR_COMP_XOR      2u

#define NV50_CURSOR_WHY_NONE      0u
#define NV50_CURSOR_WHY_SIZE      1u    /* larger than 64x64 */
#define NV50_CURSOR_WHY_FORMAT    2u    /* an XOR depth the converter does not take, or too few bytes */
#define NV50_CURSOR_WHY_NOCHAN    3u    /* the cursor channel is not up (its init failed), or no native mode */

/* CURSOR_MOVE: the hot spot's position in desktop pixels, signed (a cursor
 * partly off the top or left edge has negative coordinates); the engine
 * clips. Clients that move the cursor at interrupt time use the user page
 * instead (nv50_info.curs_lin): wait until the FREE count is at least 4
 * (a bounded spin; it is after every UPDATE has been taken), write
 * NV50_CURS_POINT = (x - hot_x) & 0xffff | (y - hot_y) << 16 (the image's
 * top-left, signed 16-bit: the engine's hot spot is programmed 0), then
 * NV50_CURS_UPDATE = 0. Two stores, no lock, nothing allocated. */
struct nv50_cursor_move_in {
    u32 x, y;               /* signed 32-bit values */
};

#define NV50_CURS_FREE      0x08u   /* r: bits 5:0 = free slots */
#define NV50_CURS_UPDATE    0x80u   /* w: 0 (bit 0 = interlock with the core channel, unused) */
#define NV50_CURS_POINT     0x84u   /* w: x 15:0, y 31:16, signed */

/* ---------------------------------------------------------------- gamma (API 9, no bump)
 * The display's gamma ramp: GDI's SetDeviceGammaRamp (nv50.drv's
 * DDIGammaRamp, which DirectDraw's IDirectDrawGammaControl and Direct3D
 * 8's SetGammaRamp end in on Win9x). `ramp` holds the 768 16-bit words of
 * the ramp, red[256] then green[256] then blue[256], two per dword with
 * the lower-numbered word in the low half: on a little-endian CPU exactly
 * the bytes of GDI's WORD[3][256], DDGAMMARAMP and D3DGAMMARAMP, so a
 * client copies the 1536 bytes as they are. Entry i maps colour level i
 * (the 8-bit component, or a 5/6-bit one widened) to the output level
 * ramp[i] / 65535.
 *
 * Native modes: a ramp is the identity when every entry's high byte is its
 * index (i * 257, i << 8, ...); then the heads show 16/32 bpp without the
 * LUT, as before. Any other ramp goes into the head's LUT (HIRES at 16/32
 * bpp, each entry rounded to 11 bits as nouveau loads its gamma_lut; at 8
 * bpp composed with the palette, entry p = ramp[palette[p]]), on every
 * head up, taken at the next vertical blank (a double-buffered table, as
 * PALETTE_SET). Every MODE_SET and MODE_RELEASE puts the identity back, so
 * does the VxD when a process that owned buffers dies without its cleanup
 * (a crashed game; DirectDraw restores its own ramp when an application
 * releases its primary surface). The VBE path takes only the identity
 * (anything else: NV50_ERR_UNSUPP).
 *
 * GAMMA_SET: in, flags and heads 0. GAMMA_GET: out, the ramp as set (the
 * identity, i * 257, after a reset), flags and the heads it is shown on.
 * GAMMA_LUT: out, read back from the hardware for tests: each head's
 * armed (active) BASE_LUT_LO/HI and CONTEXT_DMA_LUT (the core channel's
 * method mirror, nvkm nv50_disp_chan_mthd's "prev" copy), and when head 0
 * reads the driver's own LUT memory, that table's 257 entries of
 * (R, G, B, pad) 16-bit words (11 bits << 3; the palette's 8-bit values
 * << 6), two words per dword like `ramp`. */
struct nv50_gamma {
    u32 flags;              /* GET: NV50_GAMMAF_*; SET: 0 */
    u32 heads;              /* GET: bit h while head h shows the ramp; SET: 0 */
    u32 ramp[384];          /* 768 u16: red[256], green[256], blue[256] */
};
#define NV50_GAMMAF_ON      (1u << 0)   /* not the identity: the heads' LUT carries it */
#define NV50_GAMMAF_NATIVE  (1u << 1)   /* a native mode is up (the VBE path takes the identity only) */

struct nv50_gamma_lut_out {
    u32 lut_lo[2];          /* per head: armed HEAD_SET_BASE_LUT_LO (bit 31 ENABLE, bit 30 HIRES) */
    u32 lut_hi[2];          /* armed HEAD_SET_BASE_LUT_HI (the table's VRAM offset >> 8) */
    u32 lut_ctxdma[2];      /* armed HEAD_SET_CONTEXT_DMA_LUT */
    u32 heads;              /* heads up (bit h) */
    u32 bpp;                /* the mode up (0 none) */
    u32 table_ok;           /* 1: `table` is what head 0's armed LUT_HI points at */
    u32 table_offset;       /* its VRAM offset */
    u32 table[514];         /* 257 x (R, G, B, pad) u16 */
};

/* ---------------------------------------------------------------- screen (API 9, no bump)
 * The desktop as nv50.drv has it, for clients that write into it without
 * GDI (nv50gl.dll's swap, docs/history/plans/opengl-plan.md 4.6): where it
 * lies, its format, and whether the display shows it now. nv50.drv reports
 * with SCREEN_SET: not Windows' (FOREGROUND clear) before every mode set, at
 * SwitchToBgnd (a full-screen DOS box, Ctrl+Alt+Del's text screen, the
 * monitor's power-off) and at Disable; Windows' with the geometry after
 * every mode set that succeeded (Enable, the return from a DOS box, a
 * settings change). A failed set leaves it not Windows'. The VxD clears
 * FOREGROUND itself at every native MODE_SET and every MODE_RELEASE,
 * until nv50.drv's next report. Each of these, a refused report too, adds
 * 1 to gen.
 *
 * A client writes into the desktop only while SCREEN_GET answers
 * FOREGROUND: at fb_gpu + fb_offset, pitch bytes a line; it takes its
 * geometry again whenever gen changed. Without FOREGROUND the VBIOS or a
 * DOS program may have the display, and on the VBE path the desktop's
 * VRAM is the VBIOS's VGA memory then (rule 6). The answer is a snapshot:
 * ask at every swap, just before the copy is queued. SwitchToBgnd reaches
 * nv50.drv after the VBIOS has taken the display (about 3 s on the native
 * path, docs/hw/display.md "Release and DOS boxes"); docs/open-points.md
 * has what that leaves open.
 *
 * SCREEN_SET takes FOREGROUND only with a geometry it accepts: bpp 8, 15,
 * 16, 24 or 32, width and height 1..NV50_SCREEN_MAX, pitch at least the
 * line's bytes; inside the scanout window [0, GET_INFO fb_gpu_size) (when
 * the engines are up: else SCREEN_GET checks it); with a native mode up,
 * exactly that mode (GET_INFO's fb_offset, fb_pitch, fb_width, fb_height,
 * fb_bpp). Without FOREGROUND, width 0 says no mode (the geometry is
 * cleared), else the same format checks. A report that fails is refused
 * with ERROR_INVALID_PARAMETER, FOREGROUND cleared and the geometry kept.
 * Other flag bits are ignored. A VxD from before answers
 * ERROR_NOT_SUPPORTED to both calls. */
struct nv50_screen {
    u32 gen;                /* GET: +1 at every report, native MODE_SET and MODE_RELEASE since the VxD
                             * loaded (a client compares, never orders); SET: ignored */
    u32 flags;              /* NV50_SCREENF_* */
    u32 width, height;      /* the desktop in pixels; 0 before the first report */
    u32 bpp;                /* 8 (palette), 15 (X1R5G5B5), 16 (R5G6B5), 24 (R8G8B8), 32 (X8R8G8B8) */
    u32 pitch;              /* bytes from one line to the next, as the display scans them */
    u32 fb_offset;          /* VRAM offset of the first pixel: 0 on the VBE path, GET_INFO's
                             * fb_offset with a native mode (API 5) */
    u32 reserved;           /* 0; explicit: fb_gpu at 32 under every compiler */
    gpu_addr fb_gpu;        /* GET: GET_INFO's fb_gpu (VRAM 0 in the GPU VM, 0 until the engines are
                             * up); SET: ignored */
};

#define NV50_SCREENF_FOREGROUND (1u << 0)   /* the display shows this desktop, Windows' (SET: say so) */
#define NV50_SCREENF_NATIVE     (1u << 1)   /* GET: a native mode is up (SET: ignored) */
#define NV50_SCREEN_MAX         8192u       /* the largest width and height SCREEN_SET takes */

/* ---------------------------------------------------------------- settings (API 8)
 * The driver's user settings (docs/history/plans/drivertab-plan.md): what the
 * tab in Display Properties and tools/win98/nvset set, kept by the VxD for
 * every reader. SETTINGS_GET returns the VxD's copy. SETTINGS_SET replaces it
 * with `in`, every field clamped first (core/settings.c: a number outside
 * its range becomes the nearest end, an unknown choice the default, the
 * reserved fields 0); `gen` in the input is ignored, the VxD bumps it when
 * a value changed. The out buffer (the struct again) is optional and gets
 * what was stored. The VxD keeps the copy in the registry (T2): read from
 * HKLM\Software\W98NV50\nv50 at load (one DWORD per field, named like
 * it; the defaults for what is absent, then clamped) and written back by
 * every SETTINGS_SET that changed a value (core/settings.h
 * NV50_SETTINGS_KEY); it is the only writer.
 *
 * Who reads what: nv50hal.dll vsync and fps_max (at every flip chain and
 * Direct3D context it creates, and at most every 250 ms while flipping;
 * a changed gen is a changed policy), nv50.drv primary, secondary, scale1,
 * scale2 and scale3 (at every native mode set, and at once on its
 * NV50_ESC_SETTINGS escape, T2; API 9), the
 * fan fan_mode and fan_fixed (the VxD, at load and at every SETTINGS_SET
 * that changes them, T4), nv50hal.dll aniso (at every Direct3D context,
 * and at most every 250 ms while drawing, T9; nv50gl.dll the same since
 * phase 8 G10, on GL's linear minification) and fsaa (at every full-screen
 * flip chain whose back buffers Direct3D draws into, T10), flags
 * (NV50_FLAG_TAA: nv50hal.dll at most every 250 ms while drawing,
 * nv50gl.dll once a batch; docs/history/plans/transparency-aa-plan.md TD7).
 * Fields marked reserved are stored as 0; a later API gives them a
 * meaning in which 0 is the default (the application's choice), so the
 * layout need not change for them (the last reserved slot went to
 * fps_max, 2026-11-10, and flags became a bit set of switches,
 * 2026-12-01: gamma[] is what is left). */
struct nv50_settings {
    u32 gen;                /* the VxD's generation of the copy: +1 at every SETTINGS_SET that
                             * changed a value; 0 at load */
    u32 scale1;             /* API 9 (was scale): NV50_SCALE_* of port 1 (a digital screen's
                             * picture on its timing); default NV50_SCALE_CENTRE */
    u32 vsync;              /* NV50_VSYNC_*: full-screen DirectDraw/Direct3D flips; default APP */
    u32 fps_div;            /* retired 2026-11-10 (was 1..4: at most refresh / fps_div flips a
                             * second): kept for the layout, always stored 1 (the clamp makes
                             * any other value 1), nv50hal.dll ignores it; fps_max is the one
                             * frame limit */
    u32 fan_mode;           /* NV50_FAN_* (T4); default AUTO */
    u32 fan_fixed;          /* percent for NV50_FAN_FIXED, 0..100; the fan never runs below the
                             * VBIOS's minimum duty nor below its curve: the VxD raises a floor
                             * below the minimum to it when it stores (T4); default 50 */
    u32 primary;            /* API 9 (was output): the primary port with more than one screen,
                             * 1 to 3 (3 since API 10); default 1 */
    u32 gamma[3];           /* reserved (T7, per channel): 0 */
    u32 flags;              /* NV50_FLAG_* (was reserved, same layout, 2026-12-01): switches, each
                             * 0 by default; the clamp clears the bits it does not know
                             * (NV50_FLAGS_KNOWN), so an older core reads every switch back off */
    u32 secondary;          /* API 9 (was reserved[0]): NV50_SECONDARY_*; default off */
    u32 scale2;             /* API 9 (was reserved[1]): NV50_SCALE_* of port 2; default CENTRE */
    u32 aniso;              /* T9 (was reserved[0], same layout): anisotropic filtering forced on
                             * Direct3D's linear minification, 2, 4, 8 or 16 (the samples); 0 = the
                             * application's choice, the default */
    u32 fsaa;               /* T10 (was reserved[0], same layout): full-screen antialiasing forced on
                             * the flip chains Direct3D draws into, 2, 4 or 8 (samples a pixel, the
                             * back buffers and Z rendered multisampled and resolved on Flip); since
                             * phase 8 G11 also on every OpenGL drawable (nv50gl.dll: resolved before
                             * the swap's copy and glReadPixels); 0 = the application's choice (DX8
                             * multisample types as asked), the default */
    u32 fps_max;            /* T3 (2026-11-10, was reserved[0], same layout): the frame limit, at
                             * most fps_max full-screen flips a second, NV50_FPS_MAX_LO..HI in
                             * steps of NV50_FPS_MAX_STEP (the clamp: below LO to LO, above HI to
                             * HI, else down to the step); 0 = none, the default. Kept by time
                             * (a least interval between two Flips let through), or, where flips
                             * wait for the display and the refresh is a whole multiple of it, by
                             * counting refreshes (30 at 60 Hz: every 2nd); core/settings.h
                             * nv50_flip_rule. Above the refresh it caps how many frames a game
                             * renders with vsync off; with a wait it changes nothing there */
    u32 scale3;             /* API 10: NV50_SCALE_* of port 3; default CENTRE */
};

#define NV50_FLAG_TAA       (1u << 0)   /* settings.flags: transparency antialiasing: alpha to coverage on
                                         * alpha-tested draws into a target with samples (forced FSAA, a
                                         * DX8 multisample type, a GL pixel format's samples; core/msaa.h
                                         * nv50_taa); off by default */
#define NV50_FLAGS_KNOWN    NV50_FLAG_TAA

#define NV50_FSAA_APP       0u  /* settings.fsaa: nothing forced */
#define NV50_FSAA_MAX       8u  /* the largest level (docs/history/plans/fsaa-plan.md: MULTISAMPLE_MODE 4X2) */

#define NV50_ANISO_APP      0u  /* settings.aniso: what the application sets (D3DTSS_MAXANISOTROPY) */
#define NV50_ANISO_MAX      16u /* the largest level the sampler takes (TSC 7 << 20) */

#define NV50_SECONDARY_OFF  0u  /* one screen: the primary (e.g. a multi-boot machine whose other OS
                                 * drives the second) */
#define NV50_SECONDARY_ON   1u  /* the same picture on the second screen, head 1, its own timing */

#define NV50_VSYNC_APP      0u  /* the application decides: DDFLIP_NOVSYNC / DDFLIP_INTERVALn, DX8's
                                 * PresentationInterval */
#define NV50_VSYNC_ON       1u  /* every flip is held until the display has taken the one before;
                                 * the application's flags are ignored */
#define NV50_VSYNC_OFF      2u  /* no flip waits for the display (only fps_max still holds them): a
                                 * start not taken yet is replaced (latest wins, one start per
                                 * frame reaches the display) */
#define NV50_FPS_DIV_MAX    4u  /* the largest DDFLIP_INTERVALn (fps_div's range until it retired) */
#define NV50_FPS_MAX_LO     15u /* fps_max: 15, 20, 25 .. 200 flips a second, or 0 = no limit */
#define NV50_FPS_MAX_HI     200u
#define NV50_FPS_MAX_STEP   5u

#define NV50_FAN_AUTO       0u  /* the VBIOS's curve, linear or by trip points (what core/therm.c runs) */
#define NV50_FAN_FIXED      1u  /* fan_fixed percent as a floor under the curve */
#define NV50_FAN_VBIOS      2u  /* "do not control": the PWM as the VBIOS left it at power-on (the
                                 * duty the driver found at load) and not driven at all: no
                                 * curve, no floor, no tick (owner, 2026-11-09) */

/* mode_set_in.flags (API 8, reserved): change only the scaling of the mode
 * up (id must be it), without a mode set. Unused: T2 applies a scaling
 * change with a full mode set (docs/history/plans/drivertab-plan.md), and the
 * core refuses a mode_set_in with any flag set (NV50_ERR_INVAL). */
#define NV50_MODE_SETF_VIEW_ONLY  (1u << 0)

/* THERM_GET / THERM_SET (API 8: codes and layouts reserved then; served
 * since docs/history/plans/drivertab-plan.md T4 without a layout change, so no
 * bump: an older VxD answers ERROR_NOT_SUPPORTED). GET: the sensor read now
 * and the fan as core/therm.c drives it (ok 0: the driver does not drive this
 * fan; temp and mode are still filled). SET: a mode now, not stored in the
 * settings (SETTINGS_SET is what persists and applies too); refused with
 * ERROR_NOT_SUPPORTED when the driver does not drive the fan, with
 * ERROR_INVALID_PARAMETER for an unknown mode or flags. */
struct nv50_therm_info_out {
    u32 ok;                 /* 1: the driver drives the fan; 0: it is as the VBIOS left it */
    u32 temp;               /* degrees C; NV50_THERM_NOTEMP when the sensor gives none */
    u32 duty;               /* percent now */
    u32 target;             /* percent the mode aims for at this temperature */
    u32 mode;               /* NV50_FAN_* in effect */
    u32 fixed;              /* percent for NV50_FAN_FIXED, inside min_duty..max_duty */
    u32 vbios_duty;         /* percent the VBIOS left at power-on (what NV50_FAN_VBIOS keeps) */
    u32 min_duty, max_duty; /* percent: the VBIOS's range */
    u32 t_lo, t_hi;         /* degrees C: its linear curve, min_duty at t_lo to max_duty at t_hi;
                             * a curve by trip points: its lowest and its highest point */
    u32 reserved[5];
};

#define NV50_THERM_NOTEMP   0xffffffffu

struct nv50_therm_set_in {
    u32 mode;               /* NV50_FAN_* */
    u32 fixed;              /* percent for NV50_FAN_FIXED */
    u32 flags;              /* NV50_FLAG_* (was reserved, same layout, 2026-12-01): switches, each
                             * 0 by default; the clamp clears the bits it does not know
                             * (NV50_FLAGS_KNOWN), so an older core reads every switch back off */
    u32 reserved;
};

/* CLOCKS_GET (added in API 9 as a new call, no layout changed: no bump;
 * an older VxD answers ERROR_NOT_SUPPORTED): the clocks as the PLLs are
 * set now, decoded as nouveau's nv50_clk_read (core/clk.c); nothing is
 * written. Frequencies in kHz, 0 when the domain's source is one nouveau
 * does not decode (its NV50_CLKF_* bit is then clear). The raw registers
 * follow, for the log. */
struct nv50_clocks {
    u32 flags;              /* NV50_CLKF_*: the domains decoded */
    u32 crystal;            /* the timing crystal from the strap (0x101000) */
    u32 core, shader, memory;
    u32 vdec, host, dom6;
    u32 r_mast;             /* 0x00c040: the sources */
    u32 r_core[2];          /* 0x004028, 0x00402c: nvpll control and coefficients */
    u32 r_shader[2];        /* 0x004020, 0x004024: spll */
    u32 r_mem[2];           /* 0x004008, 0x00400c: mpll */
    u32 r_xpll[2];          /* 0x004030, 0x004034 */
    u32 r_divs;             /* 0x004800: the vdec and dom6 dividers */
    u32 r_refpll;           /* 0x00e81c: the PLLs' reference on the crystal */
    u32 r_strap;            /* 0x101000 */
};

#define NV50_CLKF_CORE      (1u << 0)
#define NV50_CLKF_SHADER    (1u << 1)
#define NV50_CLKF_MEMORY    (1u << 2)
#define NV50_CLKF_VDEC      (1u << 3)
#define NV50_CLKF_HOST      (1u << 4)
#define NV50_CLKF_DOM6      (1u << 5)

/* ---------------------------------------------------------------- ports (API 9)
 * DISP_PORTS: what the probe found on each port and what each head drives
 * now (the tab's Display group). Probes first, as MODE_LIST does. */
struct nv50_port_info {
    u32 screen;             /* NV50_SCREEN_* */
    u32 edid;               /* 1: an EDID was read (the name and limits are its) */
    u32 head;               /* the head driving the port now (0 primary, 1 secondary), 0xffffffff none */
    u32 dcb_dac, dcb_tmds;  /* its DCB entries, 0xffffffff none */
    u32 load;               /* NV50_DACLOAD_* of its DAC */
    u32 pref_width, pref_height, pref_refresh;  /* the EDID's preferred timing, 0 none */
    u32 width, height, refresh;     /* the timing it receives now, 0 when no head drives it */
    u32 scale;              /* NV50_SCALE_* in effect (digital, driven) */
    u32 name[6];            /* "ENC EV2436W": the EDID's vendor and name, NUL-terminated; "" none */
    u32 socket;             /* API 10: NV50_SOCKET_*: what the socket is, where the VBIOS says it */
};

/* port_info.socket: the kind of socket, from the VBIOS's connector table
 * when it names each kind once and the port's DCB entries fit the kind
 * (core/disp/native.c nv50_native_sockets); a card with two DVI-I sockets
 * has none to tell apart */
#define NV50_SOCKET_UNKNOWN  0u
#define NV50_SOCKET_DVI      1u
#define NV50_SOCKET_VGA      2u
#define NV50_SOCKET_HDMI     3u

struct nv50_disp_ports_out {
    u32 state;              /* NV50_DISPS_* */
    u32 screens;            /* ports with a screen, 0..3 */
    u32 primary;            /* the port head 0 drives (1 to 3), 0 none */
    u32 secondary;          /* the port head 1 drives, 0 none */
    u32 sec_why;            /* NV50_SEC_* */
    u32 blind;              /* no screen found: the port driven with all its signals at the no-EDID cap
                             * (API 10; 1 was the only one before), else 0 */
    struct nv50_port_info port[NV50_PORT_MAX];
};

/* DISP_RESCAN (API 9, no bump; an older core answers the unknown code
 * with an error and the screens stay as probed at boot): reads the EDID
 * (and without one the DAC's load) again on every port except the one the
 * primary screen is on, which stays what the session started with. The
 * engine and the mode up are not touched: DISP_PORTS shows the new screens
 * at once, the picture follows at the next mode set, which nv50.drv makes
 * on NV50_ESC_SETTINGS when `stale` is set and the second screen is on.
 * Nothing is done (state says why) before the probe, after a failure and
 * while the display is released to the VBIOS. Hot-plug interrupts are not
 * used: the GeForce tab calls this when it is shown and every few seconds
 * while it is. */
struct nv50_disp_rescan_out {
    u32 state;              /* NV50_DISPS_* */
    u32 changed;            /* 1: this call found another screen situation on a port than was known */
    u32 stale;              /* 1: the screens differ from what the mode up was set with (until the next set) */
    u32 screens;            /* ports with a screen now, 0..3 */
};

/* DISP_IDENTIFY: on 1 points each head driving a screen at a picture of
 * its port's number (white on dark grey, the desktop's size and format)
 * until a call with on 0, a mode set, a SCANOUT_BASE or a release puts the
 * desktop back. The tab holds it 3 s. NV50_ERR_HW without a native mode. */
struct nv50_disp_identify_in {
    u32 on;
    u32 reserved;           /* 0 */
};

/* ---------------------------------------------------------------- log (API 9, no bump)
 * The VxD keeps its log in a ring in locked memory (core/logring.h, 4 MiB,
 * the oldest lines overwritten), its own os_log lines and the lines
 * nv50.drv and nv50hal.dll send with LOG_WRITE, each with the time since
 * the VxD loaded in front; tools/win98/nvlog reads it with LOG_READ.
 * Positions are byte counts since the VxD loaded (modulo 2^32).
 *
 * Where each part logs follows the DWORD LogTo under
 * HKLM\Software\W98NV50\nv50, which the VxD reads at load and answers in every
 * LOG_WRITE (targets): nv50.drv and nv50hal.dll ask with a LOG_WRITE of no
 * text before their first line and follow the answer.
 *   0 or absent: automatic. Under QEMU's debugcon (port 0xE9 reads back
 *      0xE9; the VxD tests it at load) nv50.drv and nv50hal.dll write
 *      port 0xE9 and the VxD COM1, as always in the VM; elsewhere
 *      (bare metal: the port reads 0xFF) the two send their lines to the
 *      ring and the VxD leaves COM1 alone.
 *   Otherwise the sum of NV50_LOGTO_*. The VxD's own lines are in the
 *   ring whatever LogTo says. */
#define NV50_LOGTO_PORT     1u      /* nv50.drv, nv50hal.dll: port 0xE9; the VxD's own lines: COM1 */
#define NV50_LOGTO_RING     2u      /* nv50.drv, nv50hal.dll: the ring (LOG_WRITE) */
#define NV50_LOGTO_COM1     4u      /* nv50.drv, nv50hal.dll: the ring, and the VxD copies their lines to COM1 (115200 baud: slow) */

/* LOG_WRITE: `len` bytes at the caller's linear address `text_lin` (as
 * CURSOR_SET's bits_lin; 16-bit callers: GetSelectorBase + offset), one or
 * more lines ('\n' ends one, '\r' is dropped, a missing last '\n' is
 * added). len 0 writes nothing: the call only answers where to log.
 * ERROR_INVALID_PARAMETER for len above NV50_LOG_WRITE_MAX or no address.
 * Also on the 16-bit PM API (in 16, out 16 bytes). */
#define NV50_LOG_WRITE_MAX  4096u
struct nv50_log_write_in {
    u32 text_lin;
    u32 len;
    u32 flags;              /* 0 */
    u32 reserved;           /* 0 */
};

struct nv50_log_write_out {
    u32 targets;            /* NV50_LOGT_*: where the caller's lines go */
    u32 logto;              /* LogTo as read at load (0: automatic) */
    u32 head;               /* the ring's write position after this call */
    u32 size;               /* the ring's bytes: 4 MiB (1 MiB before 2026-11-15), or 2 KiB when the big ring could not be allocated (then targets has no RING) */
};

#define NV50_LOGT_PORT      (1u << 0)   /* write port 0xE9 yourself */
#define NV50_LOGT_RING      (1u << 1)   /* send your lines with LOG_WRITE */
#define NV50_LOGT_COM1      (1u << 2)   /* the VxD copies them to COM1 (information) */
#define NV50_LOGT_DEBUGCON  (1u << 8)   /* information: port 0xE9 read back 0xE9 at load (QEMU's debugcon) */
#define NV50_LOGT_VXD_COM1  (1u << 9)   /* information: the VxD's own lines go to COM1 */

/* LOG_READ (DeviceIoControl only): the out buffer receives this struct,
 * then up to out_size - sizeof(struct nv50_log_read_out) bytes of the ring
 * from `from` on (whole lines while nothing is written meanwhile; the next
 * call continues at `next`). ERROR_INSUFFICIENT_BUFFER when out_size is
 * below the struct. */
struct nv50_log_read_in {
    u32 from;               /* the last read's next; ignored with NV50_LOGR_OLDEST */
    u32 flags;              /* NV50_LOGR_* */
};

#define NV50_LOGR_OLDEST    1u      /* start at the oldest line held */
#define NV50_LOGR_CLEAR     2u      /* afterwards drop everything held (oldest = head) */

struct nv50_log_read_out {
    u32 first;              /* the position of the first byte returned */
    u32 count;              /* bytes of text after this struct */
    u32 next;               /* first + count: pass it as from next time */
    u32 lost;               /* bytes between from and first that are no longer held (overwritten,
                             * or cleared); NV50_LOG_LOST_RESET: from is no position of this ring
                             * (the VxD reloaded), the read started at the oldest line */
    u32 head;               /* the write position at the read */
    u32 oldest;             /* the oldest position held after the read */
    u32 size;               /* the ring's bytes, 0: no ring */
    u32 lines;              /* lines written since the VxD loaded */
    u32 targets;            /* as nv50_log_write_out */
    u32 logto;
};

#define NV50_LOG_LOST_RESET 0xFFFFFFFFu

/* ---------------------------------------------------------------- debug */
struct nv50_reg_in {
    u32 offset;             /* BAR0 offset */
    u32 value;              /* POKE only */
};

struct nv50_reg_out {
    u32 value;
};

#endif /* NV50CORE_API_H */
