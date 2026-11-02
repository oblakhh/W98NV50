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
 *    compilers. */
#define NV50CORE_API_VERSION   3u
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
    NV50_IOCTL_CHAN_CREATE   = 0x0020,
    NV50_IOCTL_CHAN_DESTROY  = 0x0021,
    NV50_IOCTL_FENCE_WAIT    = 0x0030,
    NV50_IOCTL_SUBMIT        = 0x0031,   /* debug path only */
    NV50_IOCTL_MODE_LIST     = 0x0040,
    NV50_IOCTL_MODE_SET      = 0x0041,
    NV50_IOCTL_SCANOUT_BASE  = 0x0042,
    NV50_IOCTL_SCANOUT_STATUS = 0x0043,
    NV50_IOCTL_PALETTE_SET   = 0x0044,
    NV50_IOCTL_REG_PEEK      = 0x00F0,   /* debug builds only */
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
    NV50_ERR_DEBUGONLY  = 9    /* REG_PEEK/POKE on a release build */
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
    u32 fb_offset;          /* current scanout offset in VRAM (VBE framebuffer) */
    u32 fb_pitch;
    u32 fb_width, fb_height, fb_bpp;
    u32 pad0;               /* explicit: fb_gpu at 80 under every compiler */
    gpu_addr fb_gpu;        /* GPU VA of VRAM 0 as the VBE scanout window, for 2D
                             * clients drawing on the visible framebuffer (the
                             * window covers fb_offset + fb_pitch * fb_height);
                             * 0 until the engines are initialised. Was reserved
                             * space in version 2's first layout: compatible. */
    u32 fb_gpu_size;        /* bytes of VRAM from 0 mapped at fb_gpu (at least the
                             * scanout; the rest past the visible screen is free
                             * for the display driver's off-screen use, e.g.
                             * SaveScreenBitmap). 0 while fb_gpu is 0. Was
                             * reserved space: compatible. */
    u32 reserved[5];        /* sizeof stays 112 */
};

#define NV50_COREF_DEBUG        (1u << 0)   /* REG_PEEK/POKE and SUBMIT validation available */
#define NV50_COREF_NATIVE_DISP  (1u << 1)   /* native modesetting instead of VBE */
#define NV50_COREF_SYSMEM       (1u << 2)   /* NV50_BO_DOMAIN_SYSMEM allocations work */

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

/* ---------------------------------------------------------------- channels */
enum nv50_client_type {
    NV50_CLIENT_GDI   = 1,  /* nv50.drv */
    NV50_CLIENT_D3D   = 2,  /* one per Direct3D context */
    NV50_CLIENT_TOOL  = 3,  /* nv50tool, tests */
    NV50_CLIENT_DDRAW = 4   /* nv50hal.dll's DirectDraw channel, one for all processes */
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

struct nv50_chan_destroy_in {
    u32 chan;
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

/* ---------------------------------------------------------------- modes */
struct nv50_mode {
    u32 id;                 /* VBE mode number, or driver index when native */
    u32 width, height, bpp;
    u32 pitch;
    u32 refresh;            /* Hz, 0 = BIOS default */
    u32 flags;              /* NV50_MODEF_* */
};

#define NV50_MODEF_LFB       (1u << 0)
#define NV50_MODEF_PALETTE   (1u << 1)   /* 8 bpp, DAC programmable */
#define NV50_MODEF_NATIVE    (1u << 2)   /* set through the native display path */

#define NV50_MODE_LIST_MAX   64

struct nv50_mode_list_out {
    u32 count;
    struct nv50_mode modes[NV50_MODE_LIST_MAX];
};

struct nv50_mode_set_in {
    u32 id;
    u32 refresh;            /* VBE 3.0 CRTC request if non-zero */
};

struct nv50_mode_set_out {
    u32 fb_offset;
    u32 fb_pitch;
};

/* SCANOUT_BASE moves the start of the picture the head shows. In the VBE
 * modes the start must lie in the VBE window [0, fb_gpu_size) and be
 * 4-byte aligned; wait_vblank must be 0 (the caller times the write with
 * SCANOUT_STATUS: the display takes the new start when the raster line
 * next reaches take_line). */
struct nv50_scanout_base_in {
    u32 vram_offset;
    u32 wait_vblank;
};

/* PALETTE_SET: DAC entries first .. first + count - 1 (first + count <=
 * 256), each 0x00RRGGBB with 8 bits per colour; the DAC of the VBE modes
 * keeps the top 6. */
struct nv50_palette_set_in {
    u32 first;
    u32 count;
    u32 rgb[256];
};

/* SCANOUT_STATUS: where the head showing the desktop is in its frame. */
struct nv50_scanout_status_out {
    u32 head;
    u32 line;               /* raster line, 0 .. total - 1 */
    u32 total;              /* lines per frame */
    u32 active_first;       /* first visible line (vertical blank has ended) */
    u32 active_end;         /* first line of vertical blank */
    u32 sync_end;           /* vertical sync is lines 0 .. sync_end - 1 */
    u32 base;               /* scanout start, byte offset in VRAM */
    u32 frame_us;           /* one frame, from the pixel clock and the totals (0 = unknown) */
    u32 take_line;          /* the display takes a new start when line reaches this (API 3) */
};

/* ---------------------------------------------------------------- debug */
struct nv50_reg_in {
    u32 offset;             /* BAR0 offset */
    u32 value;              /* POKE only */
};

struct nv50_reg_out {
    u32 value;
};

#endif /* NV50CORE_API_H */
