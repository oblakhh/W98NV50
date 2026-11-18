/* SPDX-License-Identifier: MIT */
/*
 * types.h - fixed-width types for code shared between GCC and Open Watcom.
 *
 * Open Watcom 2 ships <stdint.h>, but its uint32_t is 'unsigned int' under
 * wcc386 while the u32 below is 'unsigned long' (the one 32-bit type both
 * wcc and wcc386 share), and wcc386 rejects mixing pointers to the two
 * (E1176, tools/gen/watcom_probes/stdint_u32_mismatch.c). So for Watcom the
 * types are spelled out here and nothing in core/ or shader/ includes
 * <stdint.h> directly. Watcom builds get no size_t from this header either.
 * Facts and checks: docs/toolchain.md, make watcom-check.
 */
#ifndef NV50CORE_TYPES_H
#define NV50CORE_TYPES_H

#if defined(NV50_HOST_LINUX)
#  include <stdint.h>
#  include <stddef.h>
   typedef uint8_t   u8;
   typedef uint16_t  u16;
   typedef uint32_t  u32;
   typedef uint64_t  u64;
   typedef int8_t    s8;
   typedef int16_t   s16;
   typedef int32_t   s32;
   typedef int64_t   s64;
   typedef uintptr_t uptr;
#elif defined(__WATCOMC__)
   typedef unsigned char      u8;
   typedef unsigned short     u16;
   typedef unsigned long      u32;
   typedef unsigned __int64   u64;
   typedef signed char        s8;
   typedef signed short       s16;
   typedef signed long        s32;
   typedef __int64            s64;
#  if defined(__386__)
     typedef unsigned long    uptr;
#  else
     typedef unsigned long    uptr;   /* 16-bit driver: flat offsets only */
#  endif
#  ifndef NULL
#    define NULL ((void *)0)
#  endif
   typedef unsigned int size_t_nv;
#elif defined(__MINGW32__)
#  include <stdint.h>
#  include <stddef.h>
   typedef uint8_t   u8;
   typedef uint16_t  u16;
   typedef uint32_t  u32;
   typedef uint64_t  u64;
   typedef int8_t    s8;
   typedef int16_t   s16;
   typedef int32_t   s32;
   typedef int64_t   s64;
   typedef uintptr_t uptr;
#else
#  error "unknown host: define NV50_HOST_LINUX, or build with Open Watcom or MinGW"
#endif

typedef int nv_bool;
#define NV_TRUE  1
#define NV_FALSE 0

/* GPU virtual address. The NV50 VM is 40 bits wide. */
typedef u64 gpu_addr;

#define NV_ARRAY_SIZE(a) ((unsigned)(sizeof(a) / sizeof((a)[0])))
#define NV_ALIGN(x, a)   (((x) + ((a) - 1)) & ~((u64)(a) - 1))
#define NV_MIN(a, b)     ((a) < (b) ? (a) : (b))
#define NV_MAX(a, b)     ((a) > (b) ? (a) : (b))

#endif /* NV50CORE_TYPES_H */
