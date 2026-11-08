/*
 * tabprobe.c - driver tab step T1 (docs/drivertab-plan.md §2.1, §3 T1):
 * which registration makes Windows 98 SE's Display Properties (desk.cpl,
 * Settings > Advanced) load a display driver's extra property page.
 *
 * A COM in-process server with one class per candidate registration, all in
 * this DLL, each under its own handler name and CLSID in tabprobe.reg:
 *
 *   A  HKLM\System\CurrentControlSet\Services\Class\Display\0002\shellex\
 *      PropertySheetHandlers  (HKR of our driver, the DDK-era hypothesis)
 *   B  HKLM\Software\Microsoft\Windows\CurrentVersion\Controls Folder\
 *      Display\shellex\PropertySheetHandlers  (the main Display sheet)
 *   C  ...\Controls Folder\Device\shellex\PropertySheetHandlers
 *      (the Advanced sheet in ReactOS/XP, R/dll/cpl/desk/advmon.c:104)
 *
 * The CLSID the shell asks for in DllGetClassObject names the registration
 * that loaded us, and every later line carries its letter; the page's tab
 * title is "nvprobe A/B/C". Each object implements IShellExtInit and
 * IShellPropSheetExt; AddPages adds one page from tabprobe.rc. Everything
 * is logged: DllMain, DllGetClassObject (CLSID, IID), every QueryInterface,
 * Initialize (pidlFolder, the data object's formats and their HGLOBAL data,
 * hkeyProgID's values and subkeys and which known key it has the contents
 * of: Win9x has no call that names an HKEY), AddPages, ReplacePage (page
 * id), the page callback, WM_INITDIALOG (the sheet's title and its tabs),
 * the sheet notifications and DllCanUnloadNow. Once per process, before the
 * first object, a registry context: the display driver keys and the
 * handlers already registered under the three bases.
 *
 * Output: port 0xE9 (QEMU debugcon, ~/win98/debugcon.log, as nv50hal.dll's
 * hal_log) and C:\TABPROBE.LOG (appended, opened and closed per line so a
 * crash keeps everything before it). Lines start "tabprobe".
 *
 * ANSI, no C runtime (-nodefaultlibs; memset/memcpy below for what GCC
 * emits itself), imports from kernel32, user32 and advapi32 only, audited
 * by check_imports.py. comctl32 (CreatePropertySheetPageA) is bound at run
 * time with GetProcAddress: the sheet's process has it loaded, and there is
 * no Win98 SE export list for comctl32 in tools/win98/exports yet.
 */
#define COBJMACROS
#define CONST_VTABLE
#include <windows.h>
#include <ole2.h>
#include <shlobj.h>
#include <prsht.h>
#include <commctrl.h>
#include <stdarg.h>
#include <stddef.h>
#include "tabprobe.h"

/* GCC would turn these loops back into calls to themselves */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);

void *memset(void *d, int c, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *p = (unsigned char *)d;
    const unsigned char *q = (const unsigned char *)s;
    while (n--) *p++ = *q++;
    return d;
}

#define LOG_FILE "C:\\TABPROBE.LOG"
#define N_REGS   3

/* The registrations of tabprobe.reg (keep both in step). */
#define CF_BASE  "Software\\Microsoft\\Windows\\CurrentVersion\\Controls Folder"
#define DISP_CLASS "System\\CurrentControlSet\\Services\\Class\\Display"
static const struct reg {
    GUID clsid;
    const char *letter;
    const char *handler;        /* subkey name under shellex\PropertySheetHandlers */
    const char *base;           /* the key that holds shellex\, under HKLM */
} regs[N_REGS] = {
    { { 0x9357C772, 0xD8A5, 0x47F1, { 0x8B, 0xC9, 0x19, 0x84, 0x3D, 0xE8, 0xBA, 0x01 } },
      "A", "nvlegacy probe A", DISP_CLASS "\\0002" },
    { { 0x9357C772, 0xD8A5, 0x47F1, { 0x8B, 0xC9, 0x19, 0x84, 0x3D, 0xE8, 0xBA, 0x02 } },
      "B", "nvlegacy probe B", CF_BASE "\\Display" },
    { { 0x9357C772, 0xD8A5, 0x47F1, { 0x8B, 0xC9, 0x19, 0x84, 0x3D, 0xE8, 0xBA, 0x03 } },
      "C", "nvlegacy probe C", CF_BASE "\\Device" },
};

static HINSTANCE g_inst;
static LONG g_objs, g_locks, g_pages, g_serial;
static UINT g_refparent;                /* PSP_USEREFPARENT: comctl32 counts live pages here */
static int g_context_done;
static char g_summary[N_REGS][600];     /* what Initialize got, shown on the page */

/* ------------------------------------------------------------------ log */

static void e9(const char *s)
{
    while (*s) {
        __asm__ volatile("outb %b0, $0xe9" : : "a"(*s));
        s++;
    }
}

static void to_file(const char *s)
{
    DWORD n;
    HANDLE h = CreateFileA(LOG_FILE, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    SetFilePointer(h, 0, NULL, FILE_END);
    WriteFile(h, s, (DWORD)lstrlenA(s), &n, NULL);
    CloseHandle(h);
}

static void plog(const char *fmt, ...)
{
    /* wvsprintfA writes at most 1024 characters and takes no size */
    char msg[1025], line[1100];
    SYSTEMTIME t;
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(msg, fmt, ap);
    va_end(ap);
    GetLocalTime(&t);
    wsprintfA(line, "tabprobe %02u:%02u:%02u.%03u p%08lX t%08lX: ", t.wHour, t.wMinute, t.wSecond,
              t.wMilliseconds, GetCurrentProcessId(), GetCurrentThreadId());
    lstrcpynA(line + lstrlenA(line), msg, (int)(sizeof line - 3 - lstrlenA(line)));
    lstrcatA(line, "\r\n");
    e9(line);
    to_file(line);
}

/* 16 bytes a line, hex and ASCII */
static void hexdump(const char *indent, const void *data, DWORD n)
{
    const BYTE *p = (const BYTE *)data;
    DWORD i, j;
    for (i = 0; i < n; i += 16) {
        char hex[16 * 3 + 1], asc[17];
        hex[0] = 0;
        for (j = 0; j < 16; j++) {
            if (i + j < n) {
                BYTE b = p[i + j];
                wsprintfA(hex + j * 3, "%02X ", b);
                asc[j] = b >= 0x20 && b < 0x7f ? (char)b : '.';
            } else {
                lstrcatA(hex, "   ");
                asc[j] = ' ';
            }
        }
        asc[16] = 0;
        plog("%s%04lX: %s|%s|", indent, i, hex, asc);
    }
}

/* ---------------------------------------------------------------- GUIDs */

static int guid_eq(const GUID *a, const GUID *b)
{
    const DWORD *x = (const DWORD *)a, *y = (const DWORD *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

static const char *guid_str(const GUID *g, char *buf)
{
    wsprintfA(buf, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", g->Data1, g->Data2, g->Data3,
              g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6],
              g->Data4[7]);
    return buf;
}

#define OLE_GUID(l) { l, 0x0000, 0x0000, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } }
static const GUID iid_unknown = OLE_GUID(0x00000000);
static const GUID iid_classfactory = OLE_GUID(0x00000001);
static const GUID iid_shellextinit = OLE_GUID(0x000214E8);
static const GUID iid_shellpropsheetext = OLE_GUID(0x000214E9);

static const struct { GUID g; const char *name; } iid_names[] = {
    { OLE_GUID(0x00000000), "IUnknown" },
    { OLE_GUID(0x00000001), "IClassFactory" },
    { OLE_GUID(0x00000003), "IMarshal" },
    { OLE_GUID(0x00000018), "IStdMarshalInfo" },
    { OLE_GUID(0x00000019), "IExternalConnection" },
    { OLE_GUID(0x0000010B), "IPersistFile" },
    { OLE_GUID(0x0000010C), "IPersist" },
    { OLE_GUID(0x0000010E), "IDataObject" },
    { OLE_GUID(0x00000112), "IOleObject" },
    { OLE_GUID(0x00000126), "IRunnableObject" },
    { OLE_GUID(0x000214E4), "IContextMenu" },
    { OLE_GUID(0x000214E8), "IShellExtInit" },
    { OLE_GUID(0x000214E9), "IShellPropSheetExt" },
    { OLE_GUID(0x000214EB), "IExtractIconA" },
    { { 0xB196B28F, 0xBAB4, 0x101A, { 0xB6, 0x9C, 0x00, 0xAA, 0x00, 0x34, 0x1D, 0x07 } }, "IClassFactory2" },
    { { 0xFC4801A3, 0x2BA9, 0x11CF, { 0xA2, 0x29, 0x00, 0xAA, 0x00, 0x3D, 0x73, 0x52 } }, "IObjectWithSite" },
    { { 0x1C733A30, 0x2A1C, 0x11CE, { 0xAD, 0xE5, 0x00, 0xAA, 0x00, 0x44, 0x77, 0x3D } }, "ICallFactory" },
};

static const char *iid_name(const GUID *g)
{
    unsigned i;
    for (i = 0; i < sizeof iid_names / sizeof iid_names[0]; i++)
        if (guid_eq(g, &iid_names[i].g)) return iid_names[i].name;
    return "unknown interface";
}

/* ------------------------------------------------------------- registry */

static const char *hkey_name(HKEY k)
{
    switch ((DWORD)(ULONG_PTR)k) {
    case 0x80000000: return "HKEY_CLASSES_ROOT";
    case 0x80000001: return "HKEY_CURRENT_USER";
    case 0x80000002: return "HKEY_LOCAL_MACHINE";
    case 0x80000003: return "HKEY_USERS";
    case 0x80000004: return "HKEY_PERFORMANCE_DATA";
    case 0x80000005: return "HKEY_CURRENT_CONFIG";
    case 0x80000006: return "HKEY_DYN_DATA";
    }
    return NULL;
}

static void value_str(DWORD type, const BYTE *data, DWORD n, char *out, int outsz)
{
    DWORD i;
    if ((type == REG_SZ || type == REG_EXPAND_SZ) && n) {
        out[0] = '"';                                   /* data is NUL-terminated by the caller */
        lstrcpynA(out + 1, (const char *)data, outsz - 3);
        lstrcatA(out, "\"");
    } else if (type == REG_DWORD && n == 4) {
        wsprintfA(out, "dword 0x%08lX", *(const DWORD *)data);
    } else {
        wsprintfA(out, "type %lu, %lu bytes:", type, n);
        for (i = 0; i < n && i < 24; i++)
            wsprintfA(out + lstrlenA(out), " %02X", data[i]);
        if (n > 24) lstrcatA(out, " ...");
    }
}

/* Values and subkey names of an open key, at most max of each. */
static void dump_key(HKEY k, const char *indent, int max)
{
    char name[300], show[300];
    BYTE data[300];
    DWORD i, nlen, dlen, type;
    LONG r;
    for (i = 0; (int)i < max; i++) {
        nlen = sizeof name;
        dlen = sizeof data - 1;
        name[0] = 0;
        name[sizeof name - 1] = 0;
        r = RegEnumValueA(k, i, name, &nlen, NULL, &type, data, &dlen);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r == ERROR_MORE_DATA) {
            plog("%svalue \"%s\": more than %lu bytes", indent, name, (DWORD)sizeof data - 1);
            continue;
        }
        if (r != ERROR_SUCCESS) {
            plog("%sRegEnumValue %lu: error %ld", indent, i, r);
            break;
        }
        data[dlen] = 0;
        value_str(type, data, dlen, show, sizeof show);
        plog("%svalue \"%s\" = %s", indent, name[0] ? name : "(default)", show);
    }
    if ((int)i == max) plog("%s(more values)", indent);
    for (i = 0; (int)i < max; i++) {
        nlen = sizeof name;
        r = RegEnumKeyExA(k, i, name, &nlen, NULL, NULL, NULL, NULL);
        if (r != ERROR_SUCCESS) break;
        plog("%ssubkey \"%s\"", indent, name);
    }
    if ((int)i == max) plog("%s(more subkeys)", indent);
}

/* A string value of root\path (path "" for root itself), or "-" when absent. */
static const char *read_sz(HKEY root, const char *path, const char *value, char *out, DWORD outsz)
{
    HKEY k = root;
    DWORD type, n = outsz - 1;
    lstrcpyA(out, "-");
    if (path[0] && RegOpenKeyExA(root, path, 0, KEY_READ, &k) != ERROR_SUCCESS) return out;
    if (RegQueryValueExA(k, value, NULL, &type, (BYTE *)out, &n) != ERROR_SUCCESS || type != REG_SZ)
        lstrcpyA(out, "-");
    else
        out[n] = 0;
    if (k != root) RegCloseKey(k);
    return out;
}

/* Does name start with prefix, ignoring ASCII case? */
static int prefix_ieq(const char *name, const char *prefix)
{
    for (; *prefix; name++, prefix++) {
        char a = *name, b = *prefix;
        if (a >= 'a' && a <= 'z') a = (char)(a - 32);
        if (b >= 'a' && b <= 'z') b = (char)(b - 32);
        if (a != b) return 0;
    }
    return 1;
}

/* The handlers under base\shellex\PropertySheetHandlers: name and CLSID. */
static void dump_handlers(const char *indent, const char *base)
{
    char path[600], name[300], clsid[300];
    HKEY k;
    DWORD i, nlen;
    wsprintfA(path, "%s\\shellex\\PropertySheetHandlers", base);
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &k) != ERROR_SUCCESS) {
        plog("%sno shellex\\PropertySheetHandlers", indent);
        return;
    }
    for (i = 0; i < 32; i++) {
        nlen = sizeof name;
        if (RegEnumKeyExA(k, i, name, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        plog("%shandler \"%s\" = %s", indent, name, read_sz(k, name, "", clsid, sizeof clsid));
    }
    if (i == 0) plog("%sshellex\\PropertySheetHandlers is empty", indent);
    RegCloseKey(k);
}

/* What the registry holds around the three bases, once per process: which
 * display driver key is ours, and where Microsoft's own handlers sit. */
static void context_dump(void)
{
    char name[300], path[600], v1[300], v2[300];
    HKEY k, pci;
    DWORD i, j, nlen;
    plog("context: display driver keys (HKLM\\%s\\NNNN):", DISP_CLASS);
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, DISP_CLASS, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        for (i = 0; i < 16; i++) {
            nlen = sizeof name;
            if (RegEnumKeyExA(k, i, name, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
            wsprintfA(path, "%s\\DEFAULT", name);
            plog("context:   %s: DriverDesc %s, DEFAULT\\drv %s", name, read_sz(k, name, "DriverDesc", v1, sizeof v1),
                 read_sz(k, path, "drv", v2, sizeof v2));
            wsprintfA(path, "%s\\%s", DISP_CLASS, name);
            dump_handlers("context:     ", path);
        }
        RegCloseKey(k);
    }
    plog("context: the GeForce in HKLM\\Enum\\PCI (Driver names its class key):");
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Enum\\PCI", 0, KEY_READ, &pci) == ERROR_SUCCESS) {
        for (i = 0; i < 64; i++) {
            nlen = sizeof name;
            if (RegEnumKeyExA(pci, i, name, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
            if (!prefix_ieq(name, "VEN_10DE&DEV_0615")) continue;
            if (RegOpenKeyExA(pci, name, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
            for (j = 0; j < 8; j++) {
                char inst[300];
                DWORD ilen = sizeof inst;
                if (RegEnumKeyExA(k, j, inst, &ilen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
                plog("context:   %s\\%s: Driver %s, DeviceDesc %s", name, inst, read_sz(k, inst, "Driver", v1, sizeof v1),
                     read_sz(k, inst, "DeviceDesc", v2, sizeof v2));
            }
            RegCloseKey(k);
        }
        RegCloseKey(pci);
    }
    plog("context: the sheets under HKLM\\%s:", CF_BASE);
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, CF_BASE, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        for (i = 0; i < 32; i++) {
            nlen = sizeof name;
            if (RegEnumKeyExA(k, i, name, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
            plog("context:   %s", name);
            wsprintfA(path, "%s\\%s", CF_BASE, name);
            dump_handlers("context:     ", path);
        }
        if (i == 0) plog("context:   (none)");
        RegCloseKey(k);
    } else {
        plog("context:   the key does not exist");
    }
}

/* A digest of a key's contents (subkey names, value names, types and data). */
static DWORD key_sig(HKEY k)
{
    char name[300];
    BYTE data[512];
    DWORD h = 2166136261u, i, nlen, dlen, type, n;
    for (i = 0; i < 256; i++) {
        nlen = sizeof name;
        if (RegEnumKeyExA(k, i, name, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        h = (h ^ 'K') * 16777619u;
        for (n = 0; n < nlen; n++) h = (h ^ (BYTE)name[n]) * 16777619u;
    }
    for (i = 0; i < 256; i++) {
        LONG r;
        nlen = sizeof name;
        dlen = sizeof data;
        name[0] = 0;
        name[sizeof name - 1] = 0;
        r = RegEnumValueA(k, i, name, &nlen, NULL, &type, data, &dlen);
        if (r != ERROR_SUCCESS && r != ERROR_MORE_DATA) break;
        /* after ERROR_MORE_DATA Win9x may leave nlen, type and dlen stale:
         * hash the name up to its NUL and nothing else then */
        h = (h ^ 'V') * 16777619u;
        for (n = 0; n < (DWORD)lstrlenA(name); n++) h = (h ^ (BYTE)name[n]) * 16777619u;
        if (r == ERROR_SUCCESS) {
            h = (h ^ type) * 16777619u;
            h = (h ^ dlen) * 16777619u;
            for (n = 0; n < dlen; n++) h = (h ^ data[n]) * 16777619u;
        }
    }
    return h;
}

struct ident { DWORD sig; int matches; };

static void cand_one(struct ident *id, HKEY root, const char *rootname, const char *path)
{
    HKEY k;
    if (RegOpenKeyExA(root, path, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    if (key_sig(k) == id->sig) {
        plog("Initialize:   hkeyProgID has the contents of %s\\%s", rootname, path);
        id->matches++;
    }
    RegCloseKey(k);
}

/* base, base\DEFAULT, base\shellex, its PropertySheetHandlers and every handler. */
static void cand_tree(struct ident *id, const char *base)
{
    char path[700], name[300];
    HKEY k;
    DWORD i, nlen;
    cand_one(id, HKEY_LOCAL_MACHINE, "HKLM", base);
    wsprintfA(path, "%s\\DEFAULT", base);
    cand_one(id, HKEY_LOCAL_MACHINE, "HKLM", path);
    wsprintfA(path, "%s\\shellex", base);
    cand_one(id, HKEY_LOCAL_MACHINE, "HKLM", path);
    wsprintfA(path, "%s\\shellex\\PropertySheetHandlers", base);
    cand_one(id, HKEY_LOCAL_MACHINE, "HKLM", path);
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    for (i = 0; i < 32; i++) {
        char sub[1000];
        nlen = sizeof name;
        if (RegEnumKeyExA(k, i, name, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        wsprintfA(sub, "%s\\%s", path, name);
        cand_one(id, HKEY_LOCAL_MACHINE, "HKLM", sub);
    }
    RegCloseKey(k);
}

/* cand_tree for every subkey of parent (Class\Display\NNNN, Enum instances). */
static void cand_children(struct ident *id, const char *parent, const char *prefix, int depth)
{
    char name[300], path[700];
    HKEY k;
    DWORD i, nlen;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, parent, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    for (i = 0; i < 64; i++) {
        nlen = sizeof name;
        if (RegEnumKeyExA(k, i, name, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        if (prefix && !prefix_ieq(name, prefix)) continue;
        wsprintfA(path, "%s\\%s", parent, name);
        if (depth > 1)
            cand_children(id, path, NULL, depth - 1);
        else
            cand_tree(id, path);
    }
    RegCloseKey(k);
}

/* Name hkeyProgID: a predefined root by its value, otherwise every known
 * key whose contents are the same (an empty key matches every empty one). */
static void identify_key(HKEY key)
{
    struct ident id;
    char path[300], g[40];
    int i;
    if (hkey_name(key)) {
        plog("Initialize:   hkeyProgID is the predefined %s", hkey_name(key));
        return;
    }
    id.sig = key_sig(key);
    id.matches = 0;
    cand_tree(&id, DISP_CLASS);
    cand_children(&id, DISP_CLASS, NULL, 1);
    cand_children(&id, "System\\CurrentControlSet\\Services\\Class\\Monitor", NULL, 1);
    cand_one(&id, HKEY_LOCAL_MACHINE, "HKLM", CF_BASE);
    cand_children(&id, CF_BASE, NULL, 1);
    cand_children(&id, "Enum\\PCI", "VEN_10DE", 2);
    for (i = 0; i < N_REGS; i++) {
        wsprintfA(path, "CLSID\\%s", guid_str(&regs[i].clsid, g));
        cand_one(&id, HKEY_CLASSES_ROOT, "HKCR", path);
        lstrcatA(path, "\\InprocServer32");
        cand_one(&id, HKEY_CLASSES_ROOT, "HKCR", path);
    }
    plog("Initialize:   hkeyProgID: %d known key(s) with the same contents", id.matches);
}

/* --------------------------------------------------------- data object */

static const char *cf_name(UINT cf, char *buf, int n)
{
    static const char *const std[] = { "?", "CF_TEXT", "CF_BITMAP", "CF_METAFILEPICT", "CF_SYLK", "CF_DIF",
        "CF_TIFF", "CF_OEMTEXT", "CF_DIB", "CF_PALETTE", "CF_PENDATA", "CF_RIFF", "CF_WAVE",
        "CF_UNICODETEXT", "CF_ENHMETAFILE", "CF_HDROP", "CF_LOCALE" };
    if (cf >= 1 && cf < sizeof std / sizeof std[0]) return std[cf];
    buf[0] = '"';
    if (GetClipboardFormatNameA(cf, buf + 1, n - 2) <= 0) return "unnamed";
    lstrcatA(buf, "\"");
    return buf;
}

static void dump_dataobject(IDataObject *d)
{
    IEnumFORMATETC *en = NULL;
    FORMATETC fe;
    ULONG got;
    HRESULT hr;
    int i;
    char name[260];
    hr = IDataObject_EnumFormatEtc(d, DATADIR_GET, &en);
    if (FAILED(hr) || !en) {
        plog("Initialize:   EnumFormatEtc: hr %08lX", (DWORD)hr);
        return;
    }
    for (i = 0; i < 32; i++) {
        got = 0;
        if (IEnumFORMATETC_Next(en, 1, &fe, &got) != S_OK || got != 1) break;
        plog("Initialize:   format %d: cf 0x%04X %s, tymed 0x%lX, aspect 0x%lX, lindex %ld, ptd %08lX", i,
             fe.cfFormat, cf_name(fe.cfFormat, name, sizeof name), fe.tymed, fe.dwAspect, fe.lindex,
             (DWORD)(ULONG_PTR)fe.ptd);
        if (fe.tymed & TYMED_HGLOBAL) {
            FORMATETC q = fe;
            STGMEDIUM m;
            q.tymed = TYMED_HGLOBAL;
            q.ptd = NULL;
            memset(&m, 0, sizeof m);
            hr = IDataObject_GetData(d, &q, &m);
            if (FAILED(hr)) {
                plog("Initialize:     GetData: hr %08lX", (DWORD)hr);
            } else if (m.tymed != TYMED_HGLOBAL) {
                plog("Initialize:     GetData gave tymed 0x%lX (not released)", m.tymed);
            } else {
                DWORD n = (DWORD)GlobalSize(m.hGlobal);
                const void *p = GlobalLock(m.hGlobal);
                plog("Initialize:     GetData: %lu bytes", n);
                if (p) {
                    hexdump("Initialize:       ", p, n < 512 ? n : 512);
                    GlobalUnlock(m.hGlobal);
                }
                /* ReleaseStgMedium would GlobalFree it when pUnkForRelease
                 * is NULL; a probe leaks it instead, so a data object that
                 * hands out its own HGLOBAL cannot be hurt */
                if (m.pUnkForRelease) IUnknown_Release(m.pUnkForRelease);
            }
        }
        /* fe.ptd, if any, is the enumerator's CoTaskMemAlloc: left (no ole32 import) */
    }
    plog("Initialize:   %d format(s)", i);
    IEnumFORMATETC_Release(en);
}

/* ------------------------------------------------------------ the page */

typedef HPROPSHEETPAGE (WINAPI *create_page_fn)(LPCPROPSHEETPAGEA);
typedef BOOL (WINAPI *destroy_page_fn)(HPROPSHEETPAGE);
struct dllversion { DWORD cbSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformID; };
typedef HRESULT (CALLBACK *dllgetversion_fn)(struct dllversion *);

static const char *const psn_names[] = { "PSN_SETACTIVE", "PSN_KILLACTIVE", "PSN_APPLY", "PSN_RESET", "?",
    "PSN_HELP", "PSN_WIZBACK", "PSN_WIZNEXT", "PSN_WIZFINISH", "PSN_QUERYCANCEL", "PSN_GETOBJECT", "?",
    "PSN_TRANSLATEACCELERATOR", "PSN_QUERYINITIALFOCUS" };

/* The page's DWL_USER holds its lParam + 1 (0 before WM_INITDIALOG). */
static const char *page_letter(HWND h)
{
    LONG v = GetWindowLongA(h, DWL_USER);
    int r = (int)(v & 0xff) - 1;
    return r >= 0 && r < N_REGS ? regs[r].letter : "?";
}

static INT_PTR CALLBACK page_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp;
    switch (msg) {
    case WM_INITDIALOG: {
        const PROPSHEETPAGEA *psp = (const PROPSHEETPAGEA *)lp;
        int reg = (int)(psp->lParam & 0xff);
        HWND sheet = GetParent(h), tab;
        char title[260], text[260];
        int n, i;
        SetWindowLongA(h, DWL_USER, (LONG)psp->lParam + 1);
        title[0] = 0;
        GetWindowTextA(sheet, title, sizeof title);
        plog("page %s #%lu: WM_INITDIALOG, hwnd %08lX, sheet %08lX \"%s\"", regs[reg].letter,
             (DWORD)psp->lParam >> 8, (DWORD)(ULONG_PTR)h, (DWORD)(ULONG_PTR)sheet, title);
        tab = (HWND)SendMessageA(sheet, PSM_GETTABCONTROL, 0, 0);
        n = tab ? (int)SendMessageA(tab, TCM_GETITEMCOUNT, 0, 0) : 0;
        for (i = 0; i < n; i++) {
            TCITEMA it;
            memset(&it, 0, sizeof it);
            it.mask = TCIF_TEXT;
            it.pszText = text;
            it.cchTextMax = sizeof text;
            text[0] = 0;
            SendMessageA(tab, TCM_GETITEMA, (WPARAM)i, (LPARAM)&it);
            plog("page %s:   tab %d of %d: \"%s\"", regs[reg].letter, i + 1, n, text);
        }
        SetDlgItemTextA(h, IDC_INFO, g_summary[reg]);
        return TRUE;
    }
    case WM_NOTIFY: {
        const NMHDR *nm = (const NMHDR *)lp;
        int idx = (int)PSN_FIRST - (int)nm->code;
        /* PSN_TRANSLATEACCELERATOR comes with every key press: not logged */
        if (idx >= 0 && idx < (int)(sizeof psn_names / sizeof psn_names[0]) && idx != 12)
            plog("page %s: %s", page_letter(h), psn_names[idx]);
        break;
    }
    case WM_DESTROY:
        plog("page %s: WM_DESTROY", page_letter(h));
        break;
    }
    return FALSE;
}

static UINT CALLBACK page_cb(HWND h, UINT msg, LPPROPSHEETPAGEA psp)
{
    const char *l = regs[psp->lParam & 0xff].letter;
    (void)h;
    switch (msg) {
    case PSPCB_ADDREF:
        plog("page %s: callback PSPCB_ADDREF", l);
        break;
    case PSPCB_CREATE:
        plog("page %s: callback PSPCB_CREATE", l);
        break;
    case PSPCB_RELEASE:
        plog("page %s: callback PSPCB_RELEASE, %ld page(s) left, comctl32's count %u", l,
             InterlockedDecrement(&g_pages), g_refparent);
        break;
    default:
        plog("page %s: callback message %u", l, msg);
    }
    return 1;
}

static HMODULE comctl32(void)
{
    static int logged;
    HMODULE m = GetModuleHandleA("COMCTL32.DLL");
    if (!m) {
        m = LoadLibraryA("COMCTL32.DLL");
        plog("comctl32 was not loaded in this process; LoadLibrary: %08lX", (DWORD)(ULONG_PTR)m);
    }
    if (m && !logged) {
        char path[MAX_PATH];
        dllgetversion_fn gv = (dllgetversion_fn)(void *)GetProcAddress(m, "DllGetVersion");
        struct dllversion v;
        logged = 1;
        path[0] = 0;
        GetModuleFileNameA(m, path, sizeof path);
        memset(&v, 0, sizeof v);
        v.cbSize = sizeof v;
        if (gv && SUCCEEDED(gv(&v)))
            plog("comctl32: %s, version %lu.%lu.%lu", path, v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
        else
            plog("comctl32: %s, no DllGetVersion", path);
    }
    return m;
}

/* ------------------------------------------------------- the extension */

struct probe {
    IShellExtInit init;             /* also the object's IUnknown */
    IShellPropSheetExt sheet;
    LONG refs;
    int reg;
    LONG serial;
};

#define FROM_INIT(p)  ((struct probe *)(void *)(p))
#define FROM_SHEET(p) ((struct probe *)(void *)((char *)(p) - offsetof(struct probe, sheet)))

static HRESULT probe_qi(struct probe *o, const char *via, REFIID riid, void **ppv)
{
    char g[40];
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (guid_eq(riid, &iid_unknown) || guid_eq(riid, &iid_shellextinit))
        *ppv = &o->init;
    else if (guid_eq(riid, &iid_shellpropsheetext))
        *ppv = &o->sheet;
    plog("%s #%ld: QueryInterface(%s %s) through %s: %s", regs[o->reg].letter, o->serial, guid_str(riid, g),
         iid_name(riid), via, *ppv ? "S_OK" : "E_NOINTERFACE");
    if (!*ppv) return E_NOINTERFACE;
    InterlockedIncrement(&o->refs);
    return S_OK;
}

static ULONG probe_addref(struct probe *o)
{
    return (ULONG)InterlockedIncrement(&o->refs);
}

static ULONG probe_release(struct probe *o)
{
    LONG r = InterlockedDecrement(&o->refs);
    if (r == 0) {
        plog("%s #%ld: last Release, object freed", regs[o->reg].letter, o->serial);
        HeapFree(GetProcessHeap(), 0, o);
        InterlockedDecrement(&g_objs);
    }
    return (ULONG)r;
}

static HRESULT STDMETHODCALLTYPE init_qi(IShellExtInit *t, REFIID riid, void **ppv)
{
    return probe_qi(FROM_INIT(t), "IShellExtInit", riid, ppv);
}
static ULONG STDMETHODCALLTYPE init_addref(IShellExtInit *t) { return probe_addref(FROM_INIT(t)); }
static ULONG STDMETHODCALLTYPE init_release(IShellExtInit *t) { return probe_release(FROM_INIT(t)); }

static HRESULT STDMETHODCALLTYPE init_initialize(IShellExtInit *t, PCIDLIST_ABSOLUTE pidl, IDataObject *dobj,
                                                 HKEY key)
{
    struct probe *o = FROM_INIT(t);
    const struct reg *r = &regs[o->reg];
    char *s = g_summary[o->reg], v1[200], v2[200];
    plog("%s #%ld: Initialize(pidlFolder %08lX, pdtobj %08lX, hkeyProgID %08lX)", r->letter, o->serial,
         (DWORD)(ULONG_PTR)pidl, (DWORD)(ULONG_PTR)dobj, (DWORD)(ULONG_PTR)key);
    if (pidl) {
        const BYTE *p = (const BYTE *)pidl;
        DWORD n = 0;
        while (n < 256 && !IsBadReadPtr(p + n, 2) && *(const USHORT *)(p + n))
            n += *(const USHORT *)(p + n);
        n += 2;
        plog("Initialize:   pidlFolder, %lu bytes with the terminator:", n);
        if (!IsBadReadPtr(p, n < 256 ? n : 256)) hexdump("Initialize:     ", p, n < 256 ? n : 256);
    }
    if (key) {
        plog("Initialize:   hkeyProgID's contents:");
        dump_key(key, "Initialize:     ", 40);
        plog("Initialize:   hkeyProgID's DriverDesc %s, DEFAULT\\drv %s", read_sz(key, "", "DriverDesc", v1, sizeof v1),
             read_sz(key, "DEFAULT", "drv", v2, sizeof v2));
        identify_key(key);
    }
    if (dobj) dump_dataobject(dobj);
    wsprintfA(s, "Loaded through registration %s: handler \"%s\" under HKLM\\%s\\shellex\\PropertySheetHandlers.\r\n\r\n"
              "Initialize: pidlFolder %08lX, pdtobj %08lX, hkeyProgID %08lX%s%s.\r\n\r\n"
              "Process %08lX. Details in C:\\TABPROBE.LOG and on port 0xE9.", r->letter, r->handler, r->base,
              (DWORD)(ULONG_PTR)pidl, (DWORD)(ULONG_PTR)dobj, (DWORD)(ULONG_PTR)key, hkey_name(key) ? " = " : "",
              hkey_name(key) ? hkey_name(key) : "", GetCurrentProcessId());
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE sheet_qi(IShellPropSheetExt *t, REFIID riid, void **ppv)
{
    return probe_qi(FROM_SHEET(t), "IShellPropSheetExt", riid, ppv);
}
static ULONG STDMETHODCALLTYPE sheet_addref(IShellPropSheetExt *t) { return probe_addref(FROM_SHEET(t)); }
static ULONG STDMETHODCALLTYPE sheet_release(IShellPropSheetExt *t) { return probe_release(FROM_SHEET(t)); }

static HRESULT STDMETHODCALLTYPE sheet_addpages(IShellPropSheetExt *t, LPFNSVADDPROPSHEETPAGE add, LPARAM lp)
{
    static char titles[N_REGS][16];
    struct probe *o = FROM_SHEET(t);
    const struct reg *r = &regs[o->reg];
    HMODULE cc = comctl32();
    create_page_fn create = cc ? (create_page_fn)(void *)GetProcAddress(cc, "CreatePropertySheetPageA") : NULL;
    destroy_page_fn destroy = cc ? (destroy_page_fn)(void *)GetProcAddress(cc, "DestroyPropertySheetPage") : NULL;
    PROPSHEETPAGEA psp;
    HPROPSHEETPAGE hp;
    BOOL ok;
    plog("%s #%ld: AddPages(pfnAddPage %08lX, lParam %08lX)", r->letter, o->serial, (DWORD)(ULONG_PTR)add, (DWORD)lp);
    if (!create) {
        plog("%s #%ld: AddPages: no CreatePropertySheetPageA in comctl32", r->letter, o->serial);
        return E_FAIL;
    }
    wsprintfA(titles[o->reg], "nvprobe %s", r->letter);
    memset(&psp, 0, sizeof psp);
    psp.dwSize = PROPSHEETPAGEA_V1_SIZE;
    psp.dwFlags = PSP_USETITLE | PSP_USECALLBACK | PSP_USEREFPARENT;
    psp.hInstance = g_inst;
    psp.pszTemplate = MAKEINTRESOURCEA(IDD_PROBE);
    psp.pszTitle = titles[o->reg];
    psp.pfnDlgProc = page_proc;
    psp.lParam = (LPARAM)(o->reg | (o->serial << 8));
    psp.pfnCallback = page_cb;
    psp.pcRefParent = &g_refparent;
    hp = create(&psp);
    if (!hp) {
        plog("%s #%ld: CreatePropertySheetPageA failed, error %lu", r->letter, o->serial, GetLastError());
        return E_FAIL;
    }
    InterlockedIncrement(&g_pages);
    ok = add(hp, lp);
    plog("%s #%ld: pfnAddPage(%08lX): %s", r->letter, o->serial, (DWORD)(ULONG_PTR)hp, ok ? "TRUE (page added)" : "FALSE");
    if (!ok && destroy) destroy(hp);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE sheet_replacepage(IShellPropSheetExt *t, EXPPS id, LPFNSVADDPROPSHEETPAGE rep,
                                                   LPARAM lp)
{
    struct probe *o = FROM_SHEET(t);
    plog("%s #%ld: ReplacePage(uPageID %u%s, pfnReplaceWith %08lX, lParam %08lX): E_NOTIMPL", regs[o->reg].letter,
         o->serial, id, id == 1 ? " = CPLPAGE_DISPLAY_BACKGROUND on the Display sheet" : "", (DWORD)(ULONG_PTR)rep,
         (DWORD)lp);
    return E_NOTIMPL;
}

static const IShellExtInitVtbl init_vtbl = { init_qi, init_addref, init_release, init_initialize };
static const IShellPropSheetExtVtbl sheet_vtbl = { sheet_qi, sheet_addref, sheet_release, sheet_addpages,
                                                   sheet_replacepage };

/* ------------------------------------------------------ class factories */

struct factory {
    IClassFactory cf;
    int reg;
};
#define FROM_CF(p) ((struct factory *)(void *)(p))

static HRESULT STDMETHODCALLTYPE cf_qi(IClassFactory *t, REFIID riid, void **ppv)
{
    char g[40];
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (guid_eq(riid, &iid_unknown) || guid_eq(riid, &iid_classfactory)) *ppv = t;
    plog("%s factory: QueryInterface(%s %s): %s", regs[FROM_CF(t)->reg].letter, guid_str(riid, g), iid_name(riid),
         *ppv ? "S_OK" : "E_NOINTERFACE");
    if (!*ppv) return E_NOINTERFACE;
    IClassFactory_AddRef(t);
    return S_OK;
}

/* the factories are static; a reference held by the shell keeps the DLL */
static ULONG STDMETHODCALLTYPE cf_addref(IClassFactory *t)
{
    (void)t;
    return (ULONG)InterlockedIncrement(&g_locks);
}

static ULONG STDMETHODCALLTYPE cf_release(IClassFactory *t)
{
    (void)t;
    return (ULONG)InterlockedDecrement(&g_locks);
}

static HRESULT STDMETHODCALLTYPE cf_create(IClassFactory *t, IUnknown *outer, REFIID riid, void **ppv)
{
    int reg = FROM_CF(t)->reg;
    struct probe *o;
    HRESULT hr;
    char g[40];
    plog("%s factory: CreateInstance(outer %08lX, %s %s)", regs[reg].letter, (DWORD)(ULONG_PTR)outer,
         guid_str(riid, g), iid_name(riid));
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    o = (struct probe *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *o);
    if (!o) return E_OUTOFMEMORY;
    o->init.lpVtbl = &init_vtbl;
    o->sheet.lpVtbl = &sheet_vtbl;
    o->refs = 1;
    o->reg = reg;
    o->serial = InterlockedIncrement(&g_serial);
    InterlockedIncrement(&g_objs);
    hr = probe_qi(o, "CreateInstance", riid, ppv);
    probe_release(o);
    return hr;
}

static HRESULT STDMETHODCALLTYPE cf_lock(IClassFactory *t, BOOL lock)
{
    plog("%s factory: LockServer(%d)", regs[FROM_CF(t)->reg].letter, lock);
    if (lock)
        InterlockedIncrement(&g_locks);
    else
        InterlockedDecrement(&g_locks);
    return S_OK;
}

static const IClassFactoryVtbl cf_vtbl = { cf_qi, cf_addref, cf_release, cf_create, cf_lock };
static struct factory factories[N_REGS] = { { { &cf_vtbl }, 0 }, { { &cf_vtbl }, 1 }, { { &cf_vtbl }, 2 } };

/* -------------------------------------------------------------- exports */

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID *ppv)
{
    char g1[40], g2[40];
    int i, reg = -1;
    for (i = 0; i < N_REGS; i++)
        if (guid_eq(rclsid, &regs[i].clsid)) reg = i;
    plog("DllGetClassObject(%s = %s, %s %s)", guid_str(rclsid, g1), reg >= 0 ? regs[reg].handler : "not ours",
         guid_str(riid, g2), iid_name(riid));
    if (!g_context_done) {
        g_context_done = 1;
        context_dump();
    }
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (reg < 0) return CLASS_E_CLASSNOTAVAILABLE;
    return cf_qi(&factories[reg].cf, riid, ppv);
}

STDAPI DllCanUnloadNow(void)
{
    BOOL can = g_objs == 0 && g_locks == 0 && g_pages == 0 && g_refparent == 0;
    plog("DllCanUnloadNow: objects %ld, factory refs and locks %ld, pages %ld (comctl32's count %u): %s", g_objs,
         g_locks, g_pages, g_refparent, can ? "S_OK" : "S_FALSE");
    return can ? S_OK : S_FALSE;
}

/* Entry point (-nostartfiles: no MinGW CRT startup). */
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    char mod[MAX_PATH], host[MAX_PATH];
    if (reason == DLL_PROCESS_ATTACH) {
        DWORD v = GetVersion();
        g_inst = inst;
        DisableThreadLibraryCalls(inst);
        mod[0] = host[0] = 0;
        GetModuleFileNameA(inst, mod, sizeof mod);
        GetModuleFileNameA(NULL, host, sizeof host);
        plog("DllMain(PROCESS_ATTACH): %s at %08lX in %s, Windows %lu.%lu (GetVersion %08lX)", mod,
             (DWORD)(ULONG_PTR)inst, host, v & 0xff, (v >> 8) & 0xff, v);
    } else if (reason == DLL_PROCESS_DETACH) {
        plog("DllMain(PROCESS_DETACH, %s): objects %ld, factory refs and locks %ld, pages %ld",
             reserved ? "process exit" : "FreeLibrary", g_objs, g_locks, g_pages);
    }
    return TRUE;
}
