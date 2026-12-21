/*
 * IAT hooking for Windows.
 *
 * More IAT/EAT hooking methods at
 * https://gist.github.com/denikson/93ea22c1f4e79e68466a26cbfc58af05
 */

#ifndef HOOK_H
#define HOOK_H

#include "../util/logging.h"
#include "../util/util.h"
#include <windows.h>

#define RVA2PTR(t, base, rva) ((t)(((PCHAR)(base)) + (rva)))

static IMAGE_IMPORT_DESCRIPTOR *get_import_descriptors(void *dll) {
    if (!dll)
        return NULL;

    IMAGE_DOS_HEADER *mz = (PIMAGE_DOS_HEADER)dll;
    IMAGE_NT_HEADERS *nt = RVA2PTR(PIMAGE_NT_HEADERS, mz, mz->e_lfanew);
    DWORD import_rva =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT]
            .VirtualAddress;
    if (!import_rva)
        return NULL;

    return RVA2PTR(IMAGE_IMPORT_DESCRIPTOR *, mz, import_rva);
}

static void dump_iat_dlls(void *dll) {
    IMAGE_DOS_HEADER *mz = (PIMAGE_DOS_HEADER)dll;
    IMAGE_IMPORT_DESCRIPTOR *imports = get_import_descriptors(dll);
    if (!imports) {
        LOG("No import directory found in module %p", dll);
        return;
    }

    LOG("Dumping IAT DLLs for module %p:", dll);
    for (int i = 0; i < 512 && imports[i].Name && imports[i].FirstThunk; i++) {
        char *name = RVA2PTR(char *, mz, imports[i].Name);
        LOG("  [%d] %S (OFT=0x%lx FT=0x%lx)", i, name,
            (unsigned long)imports[i].OriginalFirstThunk,
            (unsigned long)imports[i].FirstThunk);
    }
}

static bool_t iat_hook_by_name(void *dll, char const *target_name,
                               void *detour_function) {
    IMAGE_DOS_HEADER *mz = (PIMAGE_DOS_HEADER)dll;
    IMAGE_IMPORT_DESCRIPTOR *imports = get_import_descriptors(dll);
    if (!imports)
        return FALSE;

    for (int i = 0; i < 512 && imports[i].Name && imports[i].FirstThunk; i++) {
        if (!imports[i].OriginalFirstThunk)
            continue;

        char *dll_name = RVA2PTR(char *, mz, imports[i].Name);
        IMAGE_THUNK_DATA *orig =
            RVA2PTR(IMAGE_THUNK_DATA *, mz, imports[i].OriginalFirstThunk);
        void **thunk = RVA2PTR(void **, mz, imports[i].FirstThunk);

        for (; orig->u1.AddressOfData && *thunk; orig++, thunk++) {
            if (IMAGE_SNAP_BY_ORDINAL(orig->u1.Ordinal))
                continue;

            IMAGE_IMPORT_BY_NAME *imp =
                RVA2PTR(IMAGE_IMPORT_BY_NAME *, mz, orig->u1.AddressOfData);
            if (lstrcmpA((const char *)imp->Name, target_name) != 0)
                continue;

            DWORD old_state;
            if (!VirtualProtect(thunk, sizeof(void *), PAGE_READWRITE,
                                &old_state))
                return FALSE;

            void *prev = *thunk;
            *thunk = (void *)detour_function;
            VirtualProtect(thunk, sizeof(void *), old_state, &old_state);

            LOG("Hooked %S by name from %S in %p (%p -> %p)", target_name,
                dll_name, dll, prev, detour_function);
            return TRUE;
        }
    }

    return FALSE;
}

static bool_t iat_hook(void *dll, char const *target_dll, void *target_function,
                       void *detour_function) {
    IMAGE_DOS_HEADER *mz = (PIMAGE_DOS_HEADER)dll;
    IMAGE_IMPORT_DESCRIPTOR *imports = get_import_descriptors(dll);
    if (!imports)
        return FALSE;

    for (int i = 0; i < 512 && imports[i].Name && imports[i].FirstThunk; i++) {
        char *name = RVA2PTR(char *, mz, imports[i].Name);

        if (target_dll && lstrcmpiA(name, target_dll) != 0)
            continue;

        void **thunk = RVA2PTR(void **, mz, imports[i].FirstThunk);

        for (; *thunk; thunk++) {
            void *import = *thunk;

            if (import != target_function)
                continue;

            DWORD old_state;
            if (!VirtualProtect(thunk, sizeof(void *), PAGE_READWRITE,
                                &old_state))
                return FALSE;

            *thunk = (void *)detour_function;

            VirtualProtect(thunk, sizeof(void *), old_state, &old_state);

            LOG("Hooked by ptr from %S in %p (%p -> %p)", name, dll,
                target_function, detour_function);
            return TRUE;
        }
    }

    return FALSE;
}

#endif
