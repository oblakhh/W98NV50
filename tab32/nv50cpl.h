/* SPDX-License-Identifier: MIT */
/* nv50cpl.h - ids shared by nv50cpl.c and nv50cpl.rc, and the CLSID that
 * drv16/nv50.inf and nv50cpl.reg register (keep the three in step). */
#ifndef NV50CPL_H
#define NV50CPL_H

#define NV50CPL_CLSID_STR   "{3A5C76D8-D24B-4ED9-987B-3C4273421E6E}"

#define IDD_PAGE            100

/* Display: the display policy (native path only, API 9) */
#define IDC_GRP_DISP        110
#define IDC_PRIM_LBL        111
#define IDC_PRIM_1          112     /* primary port 1, 2, 3, in order */
#define IDC_PRIM_2          113
#define IDC_PRIM_3          114     /* (port 3's controls are shown on a card that has one) */
#define IDC_SEC_LBL         117
#define IDC_SEC_ON          115     /* the second screen: same picture, off, in order */
#define IDC_SEC_OFF         116
#define IDC_SCALE1_LBL      124
#define IDC_SCALE1          118     /* combo: NV50_SCALE_CENTRE .. ASPECT */
#define IDC_SCALE2_LBL      119
#define IDC_SCALE2          120
#define IDC_DISP_NOTE       121
#define IDC_IDENTIFY        122
#define IDC_SCALE3_LBL      128
#define IDC_SCALE3          129

/* Direct3D and DirectDraw: vsync and the frame limit */
#define IDC_GRP_D3D         130
#define IDC_VSYNC_LBL       131
#define IDC_VSYNC_APP       132     /* NV50_VSYNC_APP, ON, OFF, in order */
#define IDC_VSYNC_ON        133
#define IDC_VSYNC_OFF       134
#define IDC_FPS_LBL         135
#define IDC_FPS             136     /* trackbar: none, 15..200 fps in steps of 5 (fps_max) */
#define IDC_ANISO_LBL       137
#define IDC_ANISO           138     /* combo: aniso application, 2, 4, 8, 16 (T9) */
#define IDC_FSAA            139     /* combo: fsaa application, 2, 4, 8 (T10) */
#define IDC_FSAA_LBL        125     /* (ids 123-129, with IDC_TAA and the Display group's) */
#define IDC_TAA             123     /* checkbox: transparency antialiasing (flags NV50_FLAG_TAA) */
#define IDC_FSAA_NOTE       126     /* the video memory the level costs at the desktop mode */
#define IDC_FPS_VAL         127     /* the frame limit's value, beside the trackbar */

/* Fan (T4) */
#define IDC_GRP_FAN         140
#define IDC_FAN_AUTO        141     /* NV50_FAN_AUTO, FIXED, VBIOS, in order */
#define IDC_FAN_FIXED       142
#define IDC_FAN_VBIOS       143
#define IDC_FAN_NOTE        144     /* the live readout: temperature, duty, target */
#define IDC_FAN_PCT         145     /* edit: the fixed floor in percent */
#define IDC_FAN_PCT_LBL     146

/* About */
#define IDC_GRP_ABOUT       150
#define IDC_ABOUT           151

#endif
