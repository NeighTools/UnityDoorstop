#ifndef PROXY_H
#define PROXY_H

#include "../../crt.h"
#include "../../util/logging.h"
#include "../../util/util.h"
#include <windows.h>

#define ALT_POSTFIX TEXT("_alt.dll")
#define DLL_POSTFIX TEXT(".dll")

extern void load_functions(void *dll);

static inline BOOL build_dir_dll_path(WCHAR *out, UINT dir_len,
                                      char_t *module_name) {
    if (dir_len == 0 || dir_len >= MAX_PATH)
        return FALSE;
    if (out[dir_len - 1] != L'\\')
        lstrcatW(out, L"\\");
    lstrcatW(out, module_name);
    lstrcatW(out, L".dll");
    return TRUE;
}

static inline BOOL matches_expected_system_dll(LPCWSTR loaded_path,
                                               LPCWSTR expected_sys_path,
                                               char_t *module_name,
                                               size_t module_name_len) {
    if (lstrcmpiW(loaded_path, expected_sys_path) == 0)
        return TRUE;

#ifndef _WIN64
    // Under WoW64 (32-bit process on 64-bit Windows), the loader may report
    // the resolved path under SysWOW64 rather than System32.
    WCHAR *wow64_path =
        (WCHAR *)malloc((MAX_PATH + module_name_len + 32) * sizeof(WCHAR));
    if (wow64_path) {
        wow64_path[0] = L'\0';
        UINT wow64_len = GetSystemWow64DirectoryW(wow64_path, MAX_PATH);
        BOOL match = build_dir_dll_path(wow64_path, wow64_len, module_name) &&
                     lstrcmpiW(loaded_path, wow64_path) == 0;
        free(wow64_path);
        if (match)
            return TRUE;
    }
#else
    (void)module_name;
    (void)module_name_len;
#endif

    return FALSE;
}

static inline void *check_proxy_handle(void *handle, HMODULE self,
                                       LPCWSTR expected_sys_path,
                                       char_t *module_name,
                                       size_t module_name_len) {
    if (handle == NULL)
        return NULL;

    BOOL redirected = FALSE;
    WCHAR *loaded_path = (WCHAR *)malloc(MAX_PATH * sizeof(WCHAR));
    if (loaded_path) {
        loaded_path[0] = L'\0';
        GetModuleFileNameW((HMODULE)handle, loaded_path, MAX_PATH);
        LOG("  -> handle=%p (self=%p) path=%s", handle, (void *)self,
            loaded_path);
        if (expected_sys_path != NULL &&
            !matches_expected_system_dll(loaded_path, expected_sys_path,
                                         module_name, module_name_len))
            redirected = TRUE;
        free(loaded_path);
    }

    if (self != NULL && (HMODULE)handle == self) {
        LOG("  -> Loader returned Doorstop itself! Ignoring.");
        return NULL;
    }

    if (redirected) {
        LOG("  -> Loader redirected DLL away from expected path! Ignoring.");
        return NULL;
    }

    return handle;
}

static inline void load_proxy(char_t *module_name) {
    HMODULE self = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)(void *)&load_proxy, &self);

    size_t module_name_len = strlen(module_name);
    size_t path_buf_bytes = (MAX_PATH + module_name_len + 32) * sizeof(WCHAR);

    char_t *alt_name = (char_t *)malloc(
        (module_name_len + STR_LEN(ALT_POSTFIX)) * sizeof(char_t));
    strcat(strcpy(alt_name, module_name), ALT_POSTFIX);

    char_t *alt_full_path = get_full_path(alt_name);
    free(alt_name);

    LOG("Looking for original DLL from %s", alt_full_path);

    void *handle = check_proxy_handle(dlopen(alt_full_path, RTLD_LAZY), self,
                                      NULL, module_name, module_name_len);
    free(alt_full_path);

    WCHAR *sys_full_path = (WCHAR *)malloc(path_buf_bytes);
    if (sys_full_path) {
        sys_full_path[0] = L'\0';
        UINT sys_len = GetSystemDirectoryW(sys_full_path, MAX_PATH);
        if (!build_dir_dll_path(sys_full_path, sys_len, module_name))
            sys_full_path[0] = L'\0';
    }

    if (handle == NULL && sys_full_path && sys_full_path[0] != L'\0') {
        LOG("Looking for original DLL from %s", sys_full_path);
        handle = check_proxy_handle(dlopen(sys_full_path, RTLD_LAZY), self,
                                    sys_full_path, module_name,
                                    module_name_len);
    }

    if (handle == NULL && sys_full_path && sys_full_path[0] != L'\0') {
        WCHAR *tmp_path = (WCHAR *)malloc(path_buf_bytes);
        if (tmp_path) {
            tmp_path[0] = L'\0';
            DWORD tmp_len = GetTempPathW(MAX_PATH, tmp_path);
            if (tmp_len > 0 && tmp_len < MAX_PATH) {
                if (tmp_path[tmp_len - 1] != L'\\')
                    lstrcatW(tmp_path, L"\\");
                lstrcatW(tmp_path, L"doorstop_real_");
                lstrcatW(tmp_path, module_name);
                lstrcatW(tmp_path, L".dll");

                BOOL copied = CopyFileW(sys_full_path, tmp_path, FALSE);
                LOG("CopyFileW(%s -> %s) = %d (err=%lu)", sys_full_path,
                    tmp_path, copied,
                    copied ? 0UL : (unsigned long)GetLastError());

                LOG("Looking for original DLL from %s", tmp_path);
                handle = check_proxy_handle(LoadLibraryW(tmp_path), self, NULL,
                                            module_name, module_name_len);
            }
            free(tmp_path);
        }
    }

    if (sys_full_path)
        free(sys_full_path);

    ASSERT_F(handle != NULL, "Unable to load original %s.dll!", module_name);

    load_functions(handle);
}

#endif
