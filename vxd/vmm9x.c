/* SPDX-License-Identifier: MIT */
/*
 * vmm9x.c - C-convention VMM services as naked __cdecl functions.
 *
 * Each body is only the dynalink in its jump form (service | 0x8000): VMM
 * turns `int 20h; dw svc|0x8000; dw dev` into an indirect jump, so the
 * service sees our caller's stack exactly as a __cdecl call left it and
 * returns straight to that caller (vmm9x.h).
 */
#include "vmm9x.h"

#define VMM_JMP(svc) _asm { int 20h } _asm { dw 0x8000 + svc } _asm { dw 0x0001 }

__declspec(naked) u32 __cdecl vmm_heap_allocate(u32 bytes, u32 flags)
{
    (void)bytes; (void)flags;
    VMM_JMP(VMM__HeapAllocate)
}

__declspec(naked) u32 __cdecl vmm_heap_free(u32 addr, u32 flags)
{
    (void)addr; (void)flags;
    VMM_JMP(VMM__HeapFree)
}

__declspec(naked) unsigned long long __cdecl vmm_page_allocate(u32 pages, u32 type, u32 vm, u32 align_mask,
                                                               u32 min_phys, u32 max_phys, u32 *phys, u32 flags)
{
    (void)pages; (void)type; (void)vm; (void)align_mask; (void)min_phys; (void)max_phys; (void)phys; (void)flags;
    VMM_JMP(VMM__PageAllocate)
}

__declspec(naked) u32 __cdecl vmm_page_free(u32 handle, u32 flags)
{
    (void)handle; (void)flags;
    VMM_JMP(VMM__PageFree)
}

__declspec(naked) u32 __cdecl vmm_map_phys_to_linear(u32 phys, u32 bytes, u32 flags)
{
    (void)phys; (void)bytes; (void)flags;
    VMM_JMP(VMM__MapPhysToLinear)
}

__declspec(naked) u32 __cdecl vmm_selector_map_flat(u32 vm, u32 selector, u32 flags)
{
    (void)vm; (void)selector; (void)flags;
    VMM_JMP(VMM__SelectorMapFlat)
}

__declspec(naked) unsigned long long __cdecl vmm_get_descriptor(u32 selector, u32 vm, u32 flags)
{
    (void)selector; (void)vm; (void)flags;
    VMM_JMP(VMM__GetDescriptor)
}

__declspec(naked) u32 __cdecl vmm_reg_open_key(u32 key, const char *sub, u32 *out)
{
    (void)key; (void)sub; (void)out;
    VMM_JMP(VMM__RegOpenKey)
}

__declspec(naked) u32 __cdecl vmm_reg_create_key(u32 key, const char *sub, u32 *out)
{
    (void)key; (void)sub; (void)out;
    VMM_JMP(VMM__RegCreateKey)
}

__declspec(naked) u32 __cdecl vmm_reg_close_key(u32 key)
{
    (void)key;
    VMM_JMP(VMM__RegCloseKey)
}

__declspec(naked) u32 __cdecl vmm_reg_enum_value(u32 key, u32 index, char *name, u32 *name_len, u32 *reserved, u32 *type,
                                                 void *data, u32 *size)
{
    (void)key; (void)index; (void)name; (void)name_len; (void)reserved; (void)type; (void)data; (void)size;
    VMM_JMP(VMM__RegEnumValue)
}

__declspec(naked) u32 __cdecl vmm_reg_query_value_ex(u32 key, const char *name, u32 *reserved, u32 *type, void *data,
                                                     u32 *size)
{
    (void)key; (void)name; (void)reserved; (void)type; (void)data; (void)size;
    VMM_JMP(VMM__RegQueryValueEx)
}

__declspec(naked) u32 __cdecl vmm_reg_set_value_ex(u32 key, const char *name, u32 reserved, u32 type, const void *data,
                                                   u32 size)
{
    (void)key; (void)name; (void)reserved; (void)type; (void)data; (void)size;
    VMM_JMP(VMM__RegSetValueEx)
}

__declspec(naked) u32 __cdecl vmm_reg_flush_key(u32 key)
{
    (void)key;
    VMM_JMP(VMM__RegFlushKey)
}

/* MTRR.VXD (vmm9x.h): Get_Version in its register form, carry = absent. */
__declspec(naked) u32 __cdecl mtrr_get_version(void)
{
    _asm {
        int     20h
        dw      0x0000
        dw      0x004A
        jc      absent
        or      eax, 1          ; present, whatever the version reads
        ret
    absent:
        xor     eax, eax
        ret
    }
}

__declspec(naked) u32 __stdcall mtrr_set_physical_cache_type_range(u32 phys_lo, u32 phys_hi, u32 bytes, u32 type)
{
    (void)phys_lo; (void)phys_hi; (void)bytes; (void)type;
    _asm { int 20h } _asm { dw 0x8000 + 0x0001 } _asm { dw 0x004A }
}

/* VWIN32_GetCurrentProcessHandle (vmm9x.h): EAX only; the rest kept */
__declspec(naked) u32 __cdecl vwin32_current_process(void)
{
    _asm {
        push    ebx
        push    ecx
        push    edx
        push    esi
        push    edi
        push    ebp
        int     20h
        dw      0x000D
        dw      0x002A
        pop     ebp
        pop     edi
        pop     esi
        pop     edx
        pop     ecx
        pop     ebx
        ret
    }
}
