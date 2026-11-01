/*
 * ioctl.c - DeviceIoControl requests on \\.\NV50CORE (api.h).
 *
 * Buffers are the calling process's linear addresses; W32_DEVICEIOCONTROL
 * runs in that process's context, so they are dereferenced directly after
 * the size checks. Results go back through out_buf and, when the caller
 * passed one, *bytes_returned.
 */
#include "vxd.h"

static u32 reply(struct dioc_params *p, const void *data, u32 size)
{
    if (!p->out_buf || p->out_size < size) return ERROR_INSUFFICIENT_BUFFER;
    os_memcpy((void *)p->out_buf, data, size);
    if (p->bytes_returned) *(u32 *)p->bytes_returned = size;
    return 0;
}

u32 vxd_ioctl(struct nv50_core *c, nv_bool core_open, struct dioc_params *p)
{
    switch (p->io_control_code) {
    case DIOC_OPEN:
    case DIOC_CLOSEHANDLE:
        return 0;

    case NV50_IOCTL_GET_INFO: {
        struct nv50_info info;
        nv50_core_get_info(c, &info);
        if (!core_open) info.chipset = 0;      /* client sees "no device" */
        return reply(p, &info, sizeof info);
    }

    case NV50_IOCTL_REG_PEEK: {
        /* Read-only, any build: reads have no side effects on the
         * registers clients are expected to look at (ids, scanout state). */
        struct nv50_reg_in in;
        struct nv50_reg_out out;
        if (!core_open) return ERROR_GEN_FAILURE;
        if (!p->in_buf || p->in_size < sizeof in) return ERROR_INVALID_PARAMETER;
        os_memcpy(&in, (const void *)p->in_buf, sizeof in);
        if ((in.offset & 3u) || in.offset >= c->bar0.size) return ERROR_INVALID_PARAMETER;
        out.value = nv_rd32(c, in.offset);
        return reply(p, &out, sizeof out);
    }

    default:
        return ERROR_NOT_SUPPORTED;
    }
}
