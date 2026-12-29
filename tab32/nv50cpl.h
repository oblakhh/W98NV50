/* SPDX-License-Identifier: MIT */
/* nv50cpl.h - ids shared by nv50cpl.c and nv50cpl.rc, and the CLSID that
 * drv16/nv50.inf and nv50cpl.reg register (keep the three in step). */
#ifndef NV50CPL_H
#define NV50CPL_H

#define NV50CPL_CLSID_STR   "{3A5C76D8-D24B-4ED9-987B-3C4273421E6E}"

#define IDD_OUTPUT          100     /* a card with two sockets */
#define IDD_OUTPUT3         101     /* with three */
#define IDD_GAMES           102
#define IDD_GEFORCE         103
#define IDD_ADDGAME         104     /* the name of a game just added */

/* Output: the display policy (native path only) */
#define IDC_GRP_DESK        110
#define IDC_PRIM_LBL        111
#define IDC_PRIM_1          112     /* the desktop's socket 1, 2, 3, in order */
#define IDC_PRIM_2          113
#define IDC_PRIM_3          114     /* (IDD_OUTPUT3 alone, as IDC_SCALE3) */
#define IDC_SCALE_LBL       115
#define IDC_SCALE1          116     /* lists: NV50_SCALE_CENTRE .. ASPECT */
#define IDC_SCALE2          117
#define IDC_SCALE3          118
#define IDC_GRP_SECOND      119
#define IDC_SECOND          120     /* checkbox: secondary */
#define IDC_SECOND_NOTE     121
#define IDC_GRP_SETUP       122
#define IDC_SETUP           123     /* the desktop's mode, the timing of its screen */
#define IDC_IDENTIFY        124

/* Games: lists, each in the order of its values in nv50cpl.c (one game's
 * begin with "Default") */
#define IDC_GAME_LBL        125
#define IDC_GAME            126     /* "All games", then the games by name */
#define IDC_GAME_ADD        127
#define IDC_GAME_REMOVE     128
#define IDC_GAME_PATH       129
#define IDC_GRP_RATE        130
#define IDC_VSYNC_LBL       131
#define IDC_VSYNC           132     /* NV50_VSYNC_APP, ON, OFF */
#define IDC_FPS_LBL         133
#define IDC_FPS             134     /* fps_max: none, 15..200 in steps of 5 */
#define IDC_GRP_QUALITY     135
#define IDC_FSAA_LBL        136
#define IDC_FSAA            137     /* fsaa: application, 2, 4, 8 */
#define IDC_TAA_LBL         138
#define IDC_TAA             139     /* flags NV50_FLAG_TAA: off, on */
#define IDC_ANISO_LBL       140
#define IDC_ANISO           141     /* aniso: application, 2, 4, 8, 16 */
#define IDC_QUALITY_NOTE    142

/* IDD_ADDGAME */
#define IDC_ADD_PATH        180
#define IDC_ADD_LBL         181
#define IDC_ADD_NAME        182

/* GeForce: the fan */
#define IDC_GRP_FAN         150
#define IDC_FAN_AUTO        151     /* NV50_FAN_AUTO, FIXED, VBIOS, in order */
#define IDC_FAN_FIXED       152
#define IDC_FAN_VBIOS       153
#define IDC_FAN_NOTE        154     /* the live readout: temperature, duty */
#define IDC_FAN_PCT         155     /* edit: the floor in percent */
#define IDC_FAN_PCT_LBL     156

/* GeForce: DOS games */
#define IDC_GRP_DOS         160
#define IDC_SHADOW          161     /* checkbox: ShadowLfb in the registry */
#define IDC_SHADOW_NOTE     162

/* GeForce: About */
#define IDC_GRP_ABOUT       170
#define IDC_ABOUT           171
#define IDC_COPY_LBL        172
#define IDC_COPY            173

#endif
