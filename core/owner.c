/*
 * owner.c - reclaim what a dead process left behind (Win98 games crash).
 * The VxD calls this from its thread/process termination hook with the
 * process id; nv50tool never does.
 */
#include "nv50core/core.h"

void nv50_owner_release_all(struct nv50_core *c, u32 owner)
{
    struct nv50_bo *b, *next;
    u32 i;
    if (!owner) return;
    for (i = 1; i < NV50_MAX_CHANNELS; i++)
        if (c->chans[i].active && c->chans[i].owner == owner)
            nv50_chan_destroy(c, i);
    for (b = c->bos; b; b = next) {
        next = b->next;
        if (b->owner == owner) nv50_bo_free(c, b->handle, 0, 0);
    }
}
