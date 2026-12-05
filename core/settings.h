/* SPDX-License-Identifier: MIT */
/*
 * settings.h - the driver's user settings (docs/history/plans/drivertab-plan.md
 * T0): the defaults, the clamps, their registry form (T2), and what the vsync
 * and frame-limit settings mean for one flip.
 *
 * The structure itself is ABI (struct nv50_settings in api.h, SETTINGS_GET
 * and SETTINGS_SET). This file is the model every party shares: the VxD
 * stores through nv50_settings_store and keeps the registry copy with
 * nv50_settings_reg_* (vxd/registry.c), nv50hal.dll decides each Flip with
 * nv50_flip_rule and counts the display's take points with
 * nv50_flip_takes_line / nv50_flip_takes_time, tools/win98/nvset resets
 * with nv50_settings_defaults. Portable (CLAUDE.md rule 2), no OS calls,
 * no C library; core/tests/test_settings.c tests every rule.
 */
#ifndef NV50CORE_SETTINGS_H
#define NV50CORE_SETTINGS_H

#include "nv50core/api.h"

#define NV50_FAN_FIXED_DEFAULT  50u     /* percent: what "fixed" starts at before the user moves it */

/* nv50_settings_clamp / nv50_settings_store: which fields a call changed */
#define NV50_SETTING_SCALE1     (1u << 0)
#define NV50_SETTING_VSYNC      (1u << 1)
#define NV50_SETTING_FPS_DIV    (1u << 2)   /* retired 2026-11-10: any value but 1 is clamped */
#define NV50_SETTING_FAN_MODE   (1u << 3)
#define NV50_SETTING_FAN_FIXED  (1u << 4)
#define NV50_SETTING_PRIMARY    (1u << 5)   /* API 9: was OUTPUT */
#define NV50_SETTING_RESERVED   (1u << 6)   /* gamma[] (flags until 2026-12-01) */
#define NV50_SETTING_SECONDARY  (1u << 7)   /* API 9 */
#define NV50_SETTING_SCALE2     (1u << 8)   /* API 9 */
#define NV50_SETTING_ANISO      (1u << 9)   /* T9 */
#define NV50_SETTING_FSAA       (1u << 10)  /* T10 */
#define NV50_SETTING_FPS_MAX    (1u << 11)  /* T3, 2026-11-10 */
#define NV50_SETTING_FLAGS      (1u << 12)  /* the NV50_FLAG_* switches (docs/history/plans/transparency-aa-plan.md TD9) */
#define NV50_SETTING_DISPLAY    (NV50_SETTING_SCALE1 | NV50_SETTING_PRIMARY | NV50_SETTING_SECONDARY | NV50_SETTING_SCALE2)

/* Every field at its default, gen 0. */
void nv50_settings_defaults(struct nv50_settings *s);

/* Brings every field into its range in place: a number outside it to the
 * nearest end (fan_fixed 150 -> 100), an unknown
 * choice to the default (vsync 7 -> APP, a scale 9 -> CENTRE, primary 3 ->
 * 1, secondary 2 -> off), NONE to CENTRE (the same picture; API 9 keeps
 * one name for it), aniso to the power of two at or below it inside 2..16
 * (1 is the application's choice, 0; 6 -> 4, 99 -> 16), fsaa likewise
 * inside 2..8 (1 -> 0, 3 -> 2, 99 -> 8), fps_max 0 (none) or inside
 * 15..200 down to a step of 5 (1 -> 15, 33 -> 30, 999 -> 200), the retired
 * fps_div to 1, the flags it does not know (outside NV50_FLAGS_KNOWN)
 * cleared, the reserved fields (gamma[]) to 0. gen is left alone. Returns
 * the NV50_SETTING_* bits of the fields it changed. */
u32 nv50_settings_clamp(struct nv50_settings *s);

/* SETTINGS_SET: *cur becomes a clamped copy of *in, with cur's gen, bumped
 * by one when any value differs from the old one (gen wraps from
 * 0xffffffff to 1, never to 0, the value at load). Returns the NV50_SETTING_*
 * bits of the values that changed; *clamped (may be NULL) gets the bits the
 * clamp had to correct in *in. */
u32 nv50_settings_store(struct nv50_settings *cur, const struct nv50_settings *in, u32 *clamped);

/* The registry form (docs/history/plans/drivertab-plan.md T2):
 * HKLM\NV50_SETTINGS_KEY holds one DWORD value per stored field, named like
 * the field ("scale1", "vsync", "fps_div", "fan_mode", "fan_fixed", "primary",
 * "secondary", "scale2", "aniso", "fsaa", "fps_max", "flags"; API 9: the "scale" and "output" values of API 8
 * are no longer read, so the display starts from the policy's defaults).
 * nv50core.vxd reads them at load (a value that is absent or not a number
 * keeps its default; then the whole set is clamped) and writes all of them
 * after every SETTINGS_SET that changed a value. gen and gamma[] are not
 * stored. */
#define NV50_SETTINGS_KEY   "Software\\w98nv50\\nv50"
#define NV50_SETTINGS_NREG  12u

/* The key of the driver's former internal name (docs/history.md,
 * 2026-12-05): only nv50_settings_migrate reads it, nothing writes it. */
#define NV50_SETTINGS_KEY_OLD "Software\\nvlegacy\\nv50"

/* The i-th stored value (0 .. NV50_SETTINGS_NREG - 1): its name, and its
 * NV50_SETTING_* bit in *bit (may be NULL); NULL past the end. */
const char *nv50_settings_reg_name(u32 i, u32 *bit);

/* The field the i-th value is stored from and read into; NULL past the end. */
u32 *nv50_settings_reg_field(struct nv50_settings *s, u32 i);

/* Registry value types (the Win32 REG_* numbers) nv50_settings_reg_parse takes. */
#define NV50_REG_SZ         1u
#define NV50_REG_BINARY     3u
#define NV50_REG_DWORD      4u

/* A registry value's data as a number: REG_DWORD, or REG_BINARY of 4 bytes
 * (regedit's hex: form), little-endian; or REG_SZ with a decimal number
 * (blanks before it, anything after its digits ignored; an INF that writes
 * strings, plan §2.6). Returns 1 and the number in *v, else 0 (*v left
 * alone): another type or size, an empty string or no digit, more than
 * 32 bits of digits. */
int nv50_settings_reg_parse(u32 type, const u8 *data, u32 len, u32 *v);

/* The registry as nv50_settings_migrate uses it: Win32's calls under HKLM
 * with their arguments and results (0 or a Win32 error code). nv50core.vxd
 * passes VMM's registry services (vxd/registry.c), core/tests a table.
 * enum_value is RegEnumValue: value i's name into name (*name_len: the
 * buffer's size in, the name's length without the NUL out), its type, its
 * data (*size: the buffer's size in, the data's size out). */
#define NV50_REG_ERROR_MORE_DATA      234u
#define NV50_REG_ERROR_NO_MORE_ITEMS  259u

struct nv50_reg_ops {
    void *ctx;
    u32 (*open_key)(void *ctx, const char *path, u32 *key);     /* an existing key */
    u32 (*create_key)(void *ctx, const char *path, u32 *key);   /* the key, and its parents */
    void (*close_key)(void *ctx, u32 key);
    u32 (*enum_value)(void *ctx, u32 key, u32 i, char *name, u32 *name_len, u32 *type, u8 *data, u32 *size);
    u32 (*set_value)(void *ctx, u32 key, const char *name, u32 type, const u8 *data, u32 size);
    u32 (*flush_key)(void *ctx, u32 key);
};

/* What nv50_settings_migrate did */
#define NV50_MIGRATE_NO_OLD     0u  /* no old key: nothing to do */
#define NV50_MIGRATE_IN_USE     1u  /* the new key holds a value: nothing done */
#define NV50_MIGRATE_OLD_EMPTY  2u  /* the old key holds no value: nothing done */
#define NV50_MIGRATE_DONE       3u  /* the old key's values copied (failed counts the ones that were not) */
#define NV50_MIGRATE_FAILED     4u  /* the new key cannot be created: nothing copied */
#define NV50_MIGRATE_MAX        256u /* values copied at most */

struct nv50_migrate_result {
    u32 outcome;    /* NV50_MIGRATE_* */
    u32 copied;     /* values written to the new key */
    u32 failed;     /* values not copied: longer than the buffers, unreadable or refused */
    u32 error;      /* the first registry error, 0 none */
};

/* The one copy at the rename (docs/history.md, 2026-12-05): when
 * HKLM\NV50_SETTINGS_KEY holds no value or is not there, and
 * HKLM\NV50_SETTINGS_KEY_OLD holds at least one, every value of the old key
 * is written to the new one with its name, type and data, and the new key
 * is flushed. The old key is only read. name and data are the caller's
 * buffers for one value (name_max, data_max bytes). A value that reads
 * back with another error than ERROR_MORE_DATA ends the copy. Logs nothing:
 * nv50core.vxd runs it before its log has its targets and logs *out
 * afterwards. Once the new key holds a value, a second call does
 * nothing (IN_USE). */
void nv50_settings_migrate(const struct nv50_reg_ops *r, char *name, u32 name_max, u8 *data, u32 data_max,
                           struct nv50_migrate_result *out);

/* What one Flip does under the settings (hal32/flip.c).
 *   app_novsync   the application asked not to wait (DDFLIP_NOVSYNC; DX8's
 *                 D3DPRESENT_INTERVAL_IMMEDIATE)
 *   app_interval  the application's interval: DDFLIP_INTERVALn's n (2..4),
 *                 0 or 1 for every refresh; above 4 counts as 4
 *   frame_us      the display's frame time (SCANOUT_STATUS frame_us), 0
 *                 unknown (then the frame limit is always kept by time)
 * The settings' fps_div is not read (retired); fps_max as the clamp makes it.
 * The rule:
 *   takes   take points (display refreshes) between two starts written,
 *           1..NV50_FLIP_TAKES_MAX: the application's interval (APP only)
 *           or, where flips wait for the display, the frame limit's whole
 *           number of refreshes, the larger one (the limit is a ceiling
 *           on the rate, whatever the application asked): when 1e6 /
 *           fps_max is k frame times within 1 %, 2 <= k <= 8 (30 fps at
 *           59.94 or 60 Hz: 2; 20: 3; 15: 4; 25 at 75 Hz: 3)
 *   nowait  1: vsync is off for this flip (APP with app_novsync, or OFF):
 *           drawing on the buffer still on screen does not wait
 *           (flip_wait_for), GetFlipStatus(ISFLIPDONE) answers done
 *   latest  1: nowait with takes 1: Flip is never held; a start the display
 *           has not taken yet is replaced by the newer one (latest wins)
 *   min_us  the frame limit kept by time: 1e6 / fps_max, the least time
 *           between two Flips let through (120 fps: 8333 us); 0 = none or
 *           kept in takes. Every other case: vsync off (latest wins stays,
 *           a cap above the refresh limits the frames rendered), a wait
 *           with a limit that is not a whole number of refreshes (45 at
 *           60 Hz), or one at or above the refresh (nothing to hold there)
 *   When latest is 0 a Flip is held (DDERR_WASSTILLDRAWING) until the last
 *   start written has been taken `takes` times; when min_us is set, a Flip
 *   is held until min_us have passed since the last one let through. */
#define NV50_FLIP_TAKES_MAX     8u      /* the frame limit's takes: 15 fps at 120 Hz */

struct nv50_flip_rule {
    u32 takes;
    u32 nowait;
    u32 latest;
    u32 min_us;
};

void nv50_flip_rule(const struct nv50_settings *s, u32 app_novsync, u32 app_interval, u32 frame_us,
                    struct nv50_flip_rule *r);

/* Take points the raster has passed since a start was written, counted on
 * the display's line counter (SCANOUT_STATUS: take_line, line). The start
 * was written while the counter read `wline`; `wraps` is how often the
 * counter went back to a smaller value since (sampled at least once a
 * frame); `line` is where it is now. The display takes a start when the
 * counter reaches `take` (api.h scanout_status_out.take_line): in the frame
 * of the write if it came before take, else in the next one. */
u32 nv50_flip_takes_line(u32 wline, u32 take, u32 wraps, u32 line);

/* The same by time, `us` microseconds after a write `lines` raster lines
 * before the take point, for a caller that sampled the counter too seldom
 * to see its wraps; with a frame to spare at the first take, since the
 * guest's clocks are not the display's (hal32/flip.c flip_takes): 0 until
 * lines' time plus one frame, then one more each frame. With frame_us or
 * total 0 (unknown) one take per 50 ms. */
u32 nv50_flip_takes_time(u32 us, u32 lines, u32 total, u32 frame_us);

/* Running ahead, bounded (hal32/flip.c flip_lead): hist[0..n-1] holds the
 * fences of the last n Flips as a ring whose oldest entry is at *pos (0 =
 * none yet; the caller zeroes both for a new chain). The new Flip's fence
 * `seq` replaces the oldest, which is returned: the caller waits for it
 * before Flip returns, so the CPU is at most n frames ahead of the GPU
 * whatever the vsync rule let Flip skip. n 0 returns seq itself. */
u32 nv50_flip_lead(u32 *hist, u32 n, u32 *pos, u32 seq);

#endif
