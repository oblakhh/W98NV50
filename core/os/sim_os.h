/* SPDX-License-Identifier: MIT */
/* sim_os.h - test hooks of the simgpu OS layer (core/os/sim_os.c). Linux only. */
#ifndef NV50_SIM_OS_H
#define NV50_SIM_OS_H

struct simgpu;
struct simgpu_config;

void sim_os_configure(const struct simgpu_config *cfg);   /* before nv50_core_open; NULL = model defaults */
struct simgpu *sim_os_gpu(void);                          /* the model behind the open device */
const char *sim_os_trace_src(void);                       /* the core's current NV_SRC tag */
/* Append every error/warning log line to buf (NUL-terminated); NULL stops. */
void sim_os_log_capture(char *buf, unsigned int size);

#endif
