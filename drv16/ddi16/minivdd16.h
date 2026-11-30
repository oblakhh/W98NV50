/*
 * minivdd16.h - the display VDD's API as the 16-bit display driver calls
 * it: function numbers for the VDD's protected-mode entry point and the
 * DISPLAYINFO block VDD_GET_DISPLAY_CONFIG fills in.
 *
 * Part of nvlegacy (MIT license). Written for this project; provenance and
 * the layout check: drv16/ddi16/SOURCES.md (make drv16-check). Names are
 * the DDK's.
 *
 * Calling convention: the driver gets the entry point of VDD (device id
 * 000Ah) with INT 2Fh AX=1684h and calls it with the function number in
 * EAX and the System VM handle in EBX; further arguments (ES:DI buffer,
 * ECX size, ...) depend on the function. The mini-VDD function numbers that
 * VDD itself calls in nv50core.vxd are VxD-side and not declared here.
 *
 * Include <windows.h> first.
 */
#ifndef NV_DRV16_MINIVDD16_H
#define NV_DRV16_MINIVDD16_H

#ifndef _INC_WINDOWS
#error "minivdd16.h: include <windows.h> first"
#endif

/* Function numbers of the VDD API; they start above the range VDD keeps
 * for its own services. */
#define MINIVDD_SVC_BASE_OFFSET             0x80
#define VDD_DRIVER_REGISTER                 (MINIVDD_SVC_BASE_OFFSET + 0)
#define VDD_DRIVER_UNREGISTER               (MINIVDD_SVC_BASE_OFFSET + 1)
#define VDD_SAVE_DRIVER_STATE               (MINIVDD_SVC_BASE_OFFSET + 2)
#define VDD_REGISTER_DISPLAY_DRIVER_INFO    (MINIVDD_SVC_BASE_OFFSET + 3)
#define VDD_REGISTER_SSB_FLAGS              (MINIVDD_SVC_BASE_OFFSET + 4)
#define VDD_GET_DISPLAY_CONFIG              (MINIVDD_SVC_BASE_OFFSET + 5)
#define VDD_PRE_MODE_CHANGE                 (MINIVDD_SVC_BASE_OFFSET + 6)
#define VDD_POST_MODE_CHANGE                (MINIVDD_SVC_BASE_OFFSET + 7)
#define VDD_SET_USER_FLAGS                  (MINIVDD_SVC_BASE_OFFSET + 8)
#define VDD_SET_BUSY_FLAG_ADDR              (MINIVDD_SVC_BASE_OFFSET + 9)

#pragma pack(__push, 1)

/* Display settings from the registry and the monitor's limits, as VDD
 * returns them for VDD_GET_DISPLAY_CONFIG (ES:EDI = this block, ECX = its
 * size, EAX = 0 on success). 50 bytes. */
typedef struct tagDISPLAYINFO {
    WORD        diHdrSize;
    WORD        diInfoFlags;            /* see below */
    DWORD       diDevNodeHandle;        /* the adapter's devnode */
    char        diDriverName[16];
    WORD        diXRes;                 /* configured desktop mode */
    WORD        diYRes;
    WORD        diDPI;                  /* logical pixels per inch */
    BYTE        diPlanes;
    BYTE        diBpp;
    WORD        diRefreshRateMax;       /* Hz */
    WORD        diRefreshRateMin;
    WORD        diLowHorz;              /* monitor's sync ranges */
    WORD        diHighHorz;
    WORD        diLowVert;
    WORD        diHighVert;
    DWORD       diMonitorDevNodeHandle;
    BYTE        diHorzSyncPolarity;
    BYTE        diVertSyncPolarity;
} DISPLAYINFO;

#pragma pack(__pop)

/* DISPLAYINFO.diInfoFlags: which parts of the reply can be trusted. */
#define RETURNED_DATA_IS_STALE          0x0001  /* registry unreadable, older data returned */
#define MINIVDD_FAILED_TO_LOAD          0x0002
#define MINIVDD_CHIP_ID_DIDNT_MATCH     0x0004
#define REGISTRY_BPP_NOT_VALID          0x0008
#define REGISTRY_RESOLUTION_NOT_VALID   0x0010
#define REGISTRY_DPI_NOT_VALID          0x0020
#define MONITOR_DEVNODE_NOT_ACTIVE      0x0040  /* monitor devnode absent, so no rates */
#define MONITOR_INFO_NOT_VALID          0x0080  /* refresh-rate data unreadable */
#define MONITOR_INFO_DISABLED_BY_USER   0x0100  /* refresh-rate data to be ignored */
#define REFRESH_RATE_MAX_ONLY           0x0200  /* diRefreshRateMin was not filled in */
#define CARD_VDD_LOADED_OK              0x0400

#endif /* NV_DRV16_MINIVDD16_H */
