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

// PE format uses RVAs (Relative Virtual Addresses) to save addresses relative
// to the base of the module More info:
// https://en.wikibooks.org/wiki/X86_Disassembly/Windows_Executable_Files#Relative_Virtual_Addressing_(RVA)
//
// This helper macro converts the saved RVA to a fully valid pointer to the data
// in the PE file
#define RVA2PTR(t, base, rva) ((t)(((PCHAR)(base)) + (rva)))

static IMAGE_IMPORT_DESCRIPTOR *get_import_descriptors(void *dll,
                                                       size_t *out_count) {
    if (!dll)
        return NULL;

    IMAGE_DOS_HEADER *mz = (PIMAGE_DOS_HEADER)dll;
    IMAGE_NT_HEADERS *nt = RVA2PTR(PIMAGE_NT_HEADERS, mz, mz->e_lfanew);
    IMAGE_DATA_DIRECTORY dir =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];

    if (!dir.VirtualAddress)
        return NULL;

    if (out_count)
        *out_count = (size_t)(dir.Size / sizeof(IMAGE_IMPORT_DESCRIPTOR));

    return RVA2PTR(IMAGE_IMPORT_DESCRIPTOR *, mz, dir.VirtualAddress);
}

/**
 * @brief Hooks the given function through the Import Address Table by matching
 * the imported function name in OriginalFirstThunk across all imported DLLs.
 *
 * Handles environments that rewrite imported DLL names or function pointers
 * (e.g. compatibility layers / API extension loaders).
 *
 * @param dll Module to hook
 * @param target_name Name of the target function to search for
 * @param detour_function Address of the detour function
 * @return bool_t TRUE if successful, otherwise FALSE
 */
static bool_t iat_hook_by_name(void *dll, char const *target_name,
                               void *detour_function) {
    IMAGE_DOS_HEADER *mz = (PIMAGE_DOS_HEADER)dll;
    size_t max_count = 0;
    IMAGE_IMPORT_DESCRIPTOR *imports = get_import_descriptors(dll, &max_count);
    if (!imports)
        return FALSE;

    for (size_t i = 0; (max_count == 0 || i < max_count) && imports[i].Name &&
                       imports[i].FirstThunk;
         i++) {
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

/**
 * @brief Hooks the given function through the Import Address Table.
 * This is a simplified version that does lookup directly in the initialized
 * IAT.
 *
 * @param dll Module to hook
 * @param target_dll Name of the target DLL to search in the IAT (or NULL to
 * search all DLLs)
 * @param target_function Address of the target function to hook
 * @param detour_function Address of the detour function
 * @return bool_t TRUE if successful, otherwise FALSE
 */
static bool_t iat_hook(void *dll, char const *target_dll, void *target_function,
                       void *detour_function) {
    IMAGE_DOS_HEADER *mz = (PIMAGE_DOS_HEADER)dll;
    size_t max_count = 0;
    IMAGE_IMPORT_DESCRIPTOR *imports = get_import_descriptors(dll, &max_count);
    if (!imports)
        return FALSE;

    for (size_t i = 0; (max_count == 0 || i < max_count) && imports[i].Name &&
                       imports[i].FirstThunk;
         i++) {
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
