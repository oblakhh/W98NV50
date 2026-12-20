/* SPDX-License-Identifier: MIT */
/*
 * version.h - the release version and the name of the project (W98NV50):
 * the one place they are kept.
 *
 * Only preprocessor definitions, so that every compiler of the tree and
 * both resource compilers take it: GCC, Open Watcom (wcc386, wcc), MinGW,
 * Open Watcom's wrc (drv16/res/display.rcv) and windres (hal32/version.rc).
 * A release changes the four numbers and the string together, and the
 * INF's DriverVer (drv16/nv50.inf); `make test` checks that they agree
 * (tools/gen/check_version.py). Shell scripts read W98NV50_VERSION_STR
 * from here (install/baremetal.sh).
 *
 * What shows it: the VxD's first log line and its DDB version (major,
 * minor); the version resources of nv50.drv, nv50hal.dll, nv50cpl.dll and
 * nv50gl.dll; the GeForce tab's About box; nv50.drv's, the HAL's and the
 * ICD's first log lines; nvlog's file header; the kit's VERSION.TXT and
 * zip name. The name (W98NV50_NAME_STR) is what users see in the About
 * box, GL_VENDOR, GL_RENDERER, GL_VERSION and nvlog's header; the INF's
 * strings and the version resources spell it too (checked by
 * check_version.py), the registry key (core/settings.h) and the kit's
 * folder C:\W98NV50 carry it as well. The file names keep "nv50" and the
 * VxD's device name is NV50CORE (api.h). Not an ABI: NV50CORE_API_VERSION
 * (api.h) is the one the binaries check against each other; this number
 * is for people.
 */
#ifndef NV50CORE_VERSION_H
#define NV50CORE_VERSION_H

#define W98NV50_VERSION_MAJOR  0
#define W98NV50_VERSION_MINOR  12
#define W98NV50_VERSION_PATCH  0
#define W98NV50_VERSION_BUILD  0
#define W98NV50_VERSION_STR    "0.12.0"
/* the project's name (docs/history.md, decision log 2026-12-05) */
#define W98NV50_NAME_STR       "W98NV50"
/* the issue tracker: where the core's log line on a card the driver is not
 * confirmed on sends its owner (core/bar.c), and NV50INFO's last screen */
#define W98NV50_ISSUES_URL     "https://github.com/oblakhh/W98NV50/issues"
/* the four numbers, comma-separated: VERSIONINFO's FILEVERSION and PRODUCTVERSION */
#define W98NV50_VERSION_RC     0,12,0,0

#endif /* NV50CORE_VERSION_H */
