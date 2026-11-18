/* SPDX-License-Identifier: MIT */
/*
 * nvinput.h - the DeviceIoControl interface of nvinput.vxd, the input
 * injection VxD of the test tools (tools/remote/README.md "Input through
 * nvinput.vxd"). Not part of the driver: nv50core.vxd and
 * core/include/nv50core/api.h know nothing of it. Shared by the VxD (Open
 * Watcom wcc386) and nvagent.exe (MinGW); fixed-width types only, every
 * struct a multiple of 4 bytes without padding (the size checks below).
 *
 * Loading: CreateFile("\\\\.\\<dir>\\NVINPUT.VXD", 0, 0, NULL,
 * OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL) loads it
 * (Sys_Dynamic_Device_Init); closing the last such handle unloads it.
 * Every request first: NVINPUT_IOCTL_INFO, and refuse a VxD whose
 * version is not NVINPUT_VERSION.
 *
 * What the VxD calls, and with which registers, is in nvinput.c and the
 * README; the conventions come from the Windows 3.1 / 95 DDK documentation
 * and are verified in the VM (tools/win98/nvinput/SOURCES.md).
 */
#ifndef NVINPUT_H
#define NVINPUT_H

#include "nv50core/types.h"

#define NVINPUT_VERSION       1u
#define NVINPUT_FILE          "NVINPUT.VXD"

/* Win32 DeviceIoControl codes (any value but 0 and 0xFFFFFFFF, which are
 * VWIN32's open and close): 'NI' and a number. */
#define NVINPUT_IOCTL_INFO    0x4E490001u   /* out: struct nvinput_info */
#define NVINPUT_IOCTL_KEYS    0x4E490002u   /* in: struct nvinput_keys; out: struct nvinput_result */
#define NVINPUT_IOCTL_MOUSE   0x4E490003u   /* in: struct nvinput_mouse; out: struct nvinput_result */
#define NVINPUT_IOCTL_LOG     0x4E490004u   /* out: the VxD's log lines since the last LOG (text, "\n" each) */

/* errors (GetLastError): ERROR_INVALID_PARAMETER 87 for a request that
 * fails validation, ERROR_NOT_SUPPORTED 50 when the service it needs was
 * not found at load (info.flags), ERROR_INSUFFICIENT_BUFFER 122 for a
 * short output buffer, ERROR_INVALID_FUNCTION 1 for an unknown code. */

struct nvinput_info {          /* 40 bytes */
    u32 version;               /* NVINPUT_VERSION */
    u32 size;                  /* sizeof(struct nvinput_info) */
    u32 flags;                 /* NVINPUT_HAVE_* */
    u32 vkd_version;           /* EAX of VKD Get_Version (service 0), 0 when VKD did not answer */
    u32 vmd_version;           /* the same for VMD/VMOUSE */
    u32 vkd_services;          /* service count in VKD's DDB, 0 when not found */
    u32 vmd_services;
    u32 calls;                 /* service calls made since the load */
    u32 log_lost;              /* log bytes dropped because nobody read them */
    u32 sys_vm;                /* the system VM's handle */
};
#define NVINPUT_HAVE_KEYS      0x1u    /* VKD answers and has service 0007h (Force_Keys) */
#define NVINPUT_HAVE_MOUSE     0x2u    /* VMD answers and has service 0003h (Post_Pointer_Message) */
#define NVINPUT_HAVE_ABS       0x4u    /* VMD has service 000Bh (Post_Absolute_Pointer_Message) */
#define NVINPUT_HAVE_DEBUGCON  0x8u    /* port 0xE9 reads 0xE9 (QEMU's debugcon): every log line goes there too */

/* Set-1 scan codes as a keyboard sends them: make codes, break = make |
 * 0x80, 0xE0 / 0xE1 prefixes as bytes of their own. 1..16 bytes; 0x00 and
 * 0xFF (the keyboard's error codes) are refused, and so is a prefix as the
 * last byte. */
#define NVINPUT_MAX_SCAN       16u
struct nvinput_keys {          /* 20 bytes */
    u32 count;
    u8  scan[NVINPUT_MAX_SCAN];
};

#define NVINPUT_MOUSE_REL      1u      /* x, y: mickeys, -4096..4096 */
#define NVINPUT_MOUSE_ABS      2u      /* x, y: 0..65535 across the screen */
#define NVINPUT_BTN_LEFT       0x1u
#define NVINPUT_BTN_RIGHT      0x2u
#define NVINPUT_BTN_MIDDLE     0x4u
#define NVINPUT_MF_RAW         0x1u    /* buttons: the low byte goes into AL as it is */
struct nvinput_mouse {         /* 20 bytes */
    u32 kind;                  /* NVINPUT_MOUSE_* */
    s32 x, y;
    u32 buttons;               /* NVINPUT_BTN_* held after this packet (or AL with NVINPUT_MF_RAW) */
    u32 flags;                 /* NVINPUT_MF_* */
};

struct nvinput_result {        /* 16 bytes */
    u32 carry;                 /* the service returned with the carry flag set (VKD: its buffer is full) */
    u32 left;                  /* VKD: scan codes it did not take (ECX after a carry); else 0 */
    u32 al;                    /* VMD: the button byte passed in AL; VKD: 0 */
    u32 seq;                   /* this call's number since the load (info.calls after it) */
};

typedef char nvinput_info_size_check[sizeof(struct nvinput_info) == 40 ? 1 : -1];
typedef char nvinput_keys_size_check[sizeof(struct nvinput_keys) == 20 ? 1 : -1];
typedef char nvinput_mouse_size_check[sizeof(struct nvinput_mouse) == 20 ? 1 : -1];
typedef char nvinput_result_size_check[sizeof(struct nvinput_result) == 16 ? 1 : -1];

#endif
