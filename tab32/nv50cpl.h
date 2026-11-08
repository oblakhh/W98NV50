/* nv50cpl.h - ids shared by nv50cpl.c and nv50cpl.rc, and the CLSID that
 * drv16/nv50.inf and nv50cpl.reg register (keep the three in step). */
#ifndef NV50CPL_H
#define NV50CPL_H

#define NV50CPL_CLSID_STR   "{3A5C76D8-D24B-4ED9-987B-3C4273421E6E}"

#define IDD_PAGE            100

/* Display: scaling and outputs (native path only) */
#define IDC_GRP_DISP        110
#define IDC_SCALE_LBL       111
#define IDC_SCALE_NONE      112     /* NV50_SCALE_NONE .. ASPECT, in order */
#define IDC_SCALE_CENTRE    113
#define IDC_SCALE_FULL      114
#define IDC_SCALE_ASPECT    115
#define IDC_OUT_LBL         116
#define IDC_OUT_AUTO        117     /* NV50_OUTPUT_AUTO, TMDS, DAC, CLONE, in order */
#define IDC_OUT_TMDS        118
#define IDC_OUT_DAC         119
#define IDC_OUT_BOTH        120
#define IDC_DISP_NOTE       121

/* Direct3D and DirectDraw: vsync and the frame limit */
#define IDC_GRP_D3D         130
#define IDC_VSYNC_LBL       131
#define IDC_VSYNC_APP       132     /* NV50_VSYNC_APP, ON, OFF, in order */
#define IDC_VSYNC_ON        133
#define IDC_VSYNC_OFF       134
#define IDC_FPS_LBL         135
#define IDC_FPS             136     /* combo: fps_div 1..4 */

/* Fan (T4) */
#define IDC_GRP_FAN         140
#define IDC_FAN_AUTO        141     /* NV50_FAN_AUTO, FIXED, VBIOS, in order */
#define IDC_FAN_FIXED       142
#define IDC_FAN_VBIOS       143
#define IDC_FAN_NOTE        144

/* About */
#define IDC_GRP_ABOUT       150
#define IDC_ABOUT           151

#endif
