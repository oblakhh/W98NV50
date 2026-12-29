/* SPDX-License-Identifier: MIT */
/* profile.c - settings for one game (profile.h). */
#include "profile.h"

static const char *const names[NV50_PROFILE_N] = { "vsync", "fps_max", "aniso", "fsaa", "taa" };

const char *nv50_profile_name(u32 i)
{
    return i < NV50_PROFILE_N ? names[i] : NULL;
}

u32 nv50_profile_get(const struct nv50_settings *s, u32 i)
{
    switch (i) {
    case NV50_PROFILE_VSYNC: return s->vsync;
    case NV50_PROFILE_FPS_MAX: return s->fps_max;
    case NV50_PROFILE_ANISO: return s->aniso;
    case NV50_PROFILE_FSAA: return s->fsaa;
    case NV50_PROFILE_TAA: return (s->flags & NV50_FLAG_TAA) ? 1u : 0u;
    default: return 0;
    }
}

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

int nv50_path_same(const char *a, const char *b)
{
    if (!*a) return 0;
    while (*a && upper(*a) == upper(*b)) {
        a++;
        b++;
    }
    return !*a && !*b;
}

u32 nv50_path_near(const char *entry, const char *game)
{
    u32 i, n = 0;
    for (i = 0; entry[i]; i++)
        if (entry[i] == '\\') n = i + 1;
    if (n <= 3) return 0;
    for (i = 0; i < n; i++)
        if (upper(entry[i]) != upper(game[i])) return 0;    /* a shorter game ends here too */
    return n;
}

int nv50_process_find(const struct nv50_process *list, u32 n, u32 pid)
{
    while (n--)
        if (list[n].pid == pid) return (int)n;
    return -1;
}

void nv50_profile_apply(const struct nv50_profile *p, const struct nv50_settings *general, struct nv50_settings *out)
{
    *out = *general;
    if (p->set & (1u << NV50_PROFILE_VSYNC)) out->vsync = p->v[NV50_PROFILE_VSYNC];
    if (p->set & (1u << NV50_PROFILE_FPS_MAX)) out->fps_max = p->v[NV50_PROFILE_FPS_MAX];
    if (p->set & (1u << NV50_PROFILE_ANISO)) out->aniso = p->v[NV50_PROFILE_ANISO];
    if (p->set & (1u << NV50_PROFILE_FSAA)) out->fsaa = p->v[NV50_PROFILE_FSAA];
    if (p->set & (1u << NV50_PROFILE_TAA)) {
        if (p->v[NV50_PROFILE_TAA]) out->flags |= NV50_FLAG_TAA;
        else out->flags &= ~NV50_FLAG_TAA;
    }
    nv50_settings_clamp(out);
}
