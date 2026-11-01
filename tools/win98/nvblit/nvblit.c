/*
 * nvblit.c - phase-2 milestone test: our 2D fills and a blit on the visible
 * Win98 desktop, through nv50core.vxd and a ring-3 pushbuffer.
 *
 * Loads the VxD from its own directory (as nvinfo), creates a channel,
 * writes the pushbuffer itself with pushbuf/pb.c and pb_nv50.c, kicks
 * through the debug SUBMIT ioctl, waits with FENCE_WAIT, and checks the
 * result by reading the framebuffer back through the BAR1 mapping
 * (GET_INFO bar1_lin; VRAM 0 is the VBE scanout, BAR1's identity window).
 *
 * Draws into the current desktop mode (must be 32 bpp; geometry from GDI,
 * pitch assumed width * 4), right of the screen centre: three solid bars,
 * then a blit of the first bar to below the three. Windows repaints over
 * them as soon as anything moves.
 *
 * Also reports whether ring-3 code can read the channel control page
 * (ctrl_lin, BAR0 in the system arena), the precondition for clients that
 * kick by writing IB_PUT themselves (DESIGN.md "Submission path").
 *
 * Output: console and NVBLIT.TXT next to the program. No CRT startup;
 * msvcrt only for what GCC emits (memset/memcpy), audited by check_imports.
 */
#include <windows.h>
#include "nv50core/api.h"
#include "pb.h"
#include "pb_nv50.h"
#include "nv50_classes.h"

static HANDLE out, con, dev;
static char dir[MAX_PATH];
static u32 chan;

static void say(const char *s)
{
    DWORD n;
    if (out != INVALID_HANDLE_VALUE) WriteFile(out, s, (DWORD)lstrlenA(s), &n, NULL);
    if (con != INVALID_HANDLE_VALUE) WriteFile(con, s, (DWORD)lstrlenA(s), &n, NULL);
}

static DWORD ioctl(DWORD code, void *in, DWORD in_size, void *o, DWORD out_size)
{
    DWORD got = 0;
    if (!DeviceIoControl(dev, code, in, in_size, o, out_size, &got, NULL)) return GetLastError();
    return got == out_size ? 0 : ERROR_INVALID_DATA;
}

/* pb callbacks: kicks through the core (SUBMIT validates the IB range),
 * waits by sleeping; a short test never fills the 256 KB ring. */
static int submit_cb(struct pb *p, u32 first, u32 count, void *ctx)
{
    struct nv50_submit_in in;
    struct nv50_submit_out o;
    DWORD e;
    char buf[96];
    (void)p; (void)ctx;
    in.chan = chan;
    in.ib_first = first;
    in.ib_count = count;
    if ((e = ioctl(NV50_IOCTL_SUBMIT, &in, sizeof in, &o, sizeof o)) != 0) {
        wsprintfA(buf, "SUBMIT %lu+%lu failed: %lu\r\n", first, count, e);
        say(buf);
        return 1;
    }
    return 0;
}

static int wait_cb(struct pb *p, u32 polls, void *ctx)
{
    (void)p; (void)ctx;
    if (polls > 2000) return 1;
    Sleep(1);
    return 0;
}

static int kick_wait(struct pb *p, const char *what)
{
    struct nv50_fence_wait_in in;
    struct nv50_fence_wait_out o;
    char buf[160];
    DWORD e, t0 = GetTickCount();
    u32 seq = pb_fence(p);
    if (!seq || pb_kick(p)) {
        wsprintfA(buf, "%s: kick failed\r\n", what);
        say(buf);
        return 1;
    }
    in.chan = chan;
    in.seq = seq;
    in.timeout_ms = 2000;
    e = ioctl(NV50_IOCTL_FENCE_WAIT, &in, sizeof in, &o, sizeof o);
    wsprintfA(buf, "%s: fence %lu -> status %lu, current %lu, %lu ms%s\r\n", what, seq, e ? e : o.status,
              e ? 0 : o.current_seq, GetTickCount() - t0, (!e && o.status == NV50_OK) ? "" : "  FAILED");
    say(buf);
    return e || o.status != NV50_OK;
}

struct rect { u32 x0, y0, x1, y1, color; };

static u32 check(volatile u32 *fb, u32 stride, const struct rect *r, const char *what)
{
    u32 x, y, bad = 0, first = 0;
    char buf[160];
    for (y = r->y0; y < r->y1; y++)
        for (x = r->x0; x < r->x1; x++)
            if ((fb[y * stride + x] & 0x00ffffffu) != (r->color & 0x00ffffffu)) {
                if (!bad) first = fb[y * stride + x];
                bad++;
            }
    wsprintfA(buf, "%s (%lu,%lu)-(%lu,%lu) %06lx: %lu of %lu pixels wrong%s", what, r->x0, r->y0, r->x1, r->y1,
              r->color & 0xffffffu, bad, (r->x1 - r->x0) * (r->y1 - r->y0), bad ? ", first reads " : "\r\n");
    say(buf);
    if (bad) {
        wsprintfA(buf, "%08lx\r\n", first);
        say(buf);
    }
    return bad;
}

void __stdcall start(void)
{
    char buf[256], path[MAX_PATH + 8];
    struct nv50_info info;
    struct nv50_chan_create_in cin;
    struct nv50_chan_create_out co;
    struct nv50_chan_destroy_in din;
    struct pb pb;
    struct rect bars[3], copy;
    HDC dc;
    u32 w, h, bpp, pitch, bw, bh, x0, y0, i, bad = 0;
    DWORD e, n;

    con = GetStdHandle(STD_OUTPUT_HANDLE);
    n = GetModuleFileNameA(NULL, dir, sizeof dir);
    while (n && dir[n - 1] != '\\') n--;
    dir[n] = 0;
    wsprintfA(path, "%sNVBLIT.TXT", dir);
    out = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

    dc = GetDC(NULL);
    w = (u32)GetDeviceCaps(dc, HORZRES);
    h = (u32)GetDeviceCaps(dc, VERTRES);
    bpp = (u32)GetDeviceCaps(dc, BITSPIXEL) * (u32)GetDeviceCaps(dc, PLANES);
    ReleaseDC(NULL, dc);
    pitch = w * 4;
    wsprintfA(buf, "nvblit: desktop %lux%lux%lu, assuming pitch %lu\r\n", w, h, bpp, pitch);
    say(buf);
    if (bpp != 32 || w < 640 || h < 480) {
        say("nvblit: needs a 32 bpp desktop of at least 640x480\r\n");
        goto done;
    }

    wsprintfA(path, "\\\\.\\%sNV50CORE.VXD", dir);
    dev = CreateFileA(path, 0, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (dev == INVALID_HANDLE_VALUE) {
        wsprintfA(buf, "nvblit: CreateFile %s failed, GetLastError %lu\r\n", path, GetLastError());
        say(buf);
        goto done;
    }

    cin.pb_size = 0;
    cin.ib_entries = 0;
    cin.client_type = NV50_CLIENT_TOOL;
    if ((e = ioctl(NV50_IOCTL_CHAN_CREATE, &cin, sizeof cin, &co, sizeof co)) != 0) {
        wsprintfA(buf, "nvblit: CHAN_CREATE failed: %lu (serial.log has the reason)\r\n", e);
        say(buf);
        goto close;
    }
    chan = co.chan;
    wsprintfA(buf, "chan %lu: pb %08lx (%lu KB), ib %08lx (%lu), ctrl %08lx, fence %08lx\r\n", co.chan, co.pb_lin,
              co.pb_size >> 10, co.ib_lin, co.ib_entries, co.ctrl_lin, co.fence_lin);
    say(buf);
    if ((e = ioctl(NV50_IOCTL_GET_INFO, NULL, 0, &info, sizeof info)) != 0 || !info.fb_gpu || !info.bar1_lin) {
        wsprintfA(buf, "nvblit: GET_INFO %lu, fb_gpu %08lx%08lx, bar1_lin %08lx: no scanout mapping\r\n", e,
                  (DWORD)(info.fb_gpu >> 32), (DWORD)info.fb_gpu, info.bar1_lin);
        say(buf);
        goto destroy;
    }
    wsprintfA(buf, "scanout: GPU %08lx%08lx, CPU (BAR1) %08lx\r\n", (DWORD)(info.fb_gpu >> 32), (DWORD)info.fb_gpu,
              info.bar1_lin);
    say(buf);
    wsprintfA(buf, "ring 3: control page %sreadable, %swritable; fence page %sreadable\r\n",
              IsBadReadPtr((void *)co.ctrl_lin, 4) ? "NOT " : "", IsBadWritePtr((void *)co.ctrl_lin, 4) ? "NOT " : "",
              IsBadReadPtr((void *)co.fence_lin, 4) ? "NOT " : "");
    say(buf);

    pb_init_ptrs(&pb, (volatile u32 *)co.pb_lin, co.pb_gpu, co.pb_size, (volatile u32 *)co.ib_lin, co.ib_gpu,
                 co.ib_entries, (volatile u8 *)co.ctrl_lin, (volatile u32 *)co.fence_lin, co.fence_gpu, co.chan);
    pb.submit = submit_cb;
    pb.wait = wait_cb;
    if (pb_nv50_hwctx(&pb) || kick_wait(&pb, "hwctx")) goto destroy;

    /* three bars right of centre, then the first one copied below them */
    bw = w / 8;
    bh = h / 6;
    x0 = w / 2 + w / 16;
    y0 = h / 4;
    for (i = 0; i < 3; i++) {
        bars[i].x0 = x0 + i * bw;
        bars[i].x1 = bars[i].x0 + bw;
        bars[i].y0 = y0;
        bars[i].y1 = y0 + bh;
    }
    bars[0].color = 0xffff0000u;
    bars[1].color = 0xff00ff00u;
    bars[2].color = 0xff0000ffu;
    copy.x0 = x0 + bw;
    copy.y0 = y0 + bh + bh / 4;
    copy.x1 = copy.x0 + bw;
    copy.y1 = copy.y0 + bh;
    copy.color = bars[0].color;

    pb_space(&pb, PB_NV50_2D_SURFACE_WORDS + 3 * PB_NV50_2D_FILL_WORDS);
    pb_nv50_2d_surface(&pb, 0, info.fb_gpu, pitch, w, h, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    for (i = 0; i < 3; i++)
        pb_nv50_2d_fill(&pb, NV_G80_SURFACE_FORMAT_BGRA8_UNORM, bars[i].color, bars[i].x0, bars[i].y0, bars[i].x1,
                        bars[i].y1);
    if (kick_wait(&pb, "fills")) goto destroy;
    pb_space(&pb, PB_NV50_2D_SURFACE_WORDS + PB_NV50_2D_BLIT_WORDS);
    pb_nv50_2d_surface(&pb, 1, info.fb_gpu, pitch, w, h, NV_G80_SURFACE_FORMAT_BGRA8_UNORM);
    pb_nv50_2d_blit(&pb, copy.x0, copy.y0, bw, bh, bars[0].x0, bars[0].y0);
    if (kick_wait(&pb, "blit")) goto destroy;

    for (i = 0; i < 3; i++)
        bad += check((volatile u32 *)info.bar1_lin, pitch / 4, &bars[i], "fill");
    bad += check((volatile u32 *)info.bar1_lin, pitch / 4, &copy, "blit");
    say(bad ? "nvblit: FAILED\r\n" : "nvblit: ok, the bars are on the screen until Windows repaints\r\n");

destroy:
    din.chan = chan;
    e = ioctl(NV50_IOCTL_CHAN_DESTROY, &din, sizeof din, NULL, 0);
    wsprintfA(buf, "CHAN_DESTROY %lu: %lu\r\n", chan, e);
    say(buf);
close:
    CloseHandle(dev);
done:
    say("nvblit: done\r\n");
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    ExitProcess(0);
}
