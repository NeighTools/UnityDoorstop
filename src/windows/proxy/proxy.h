#ifndef PROXY_H
#define PROXY_H

#include "../../crt.h"
#include "../../util/logging.h"
#include "../../util/util.h"
#include <windows.h>

#define ALT_POSTFIX TEXT("_alt.dll")
#define DLL_POSTFIX TEXT(".dll")

extern void load_functions(void *dll);

static inline void *check_proxy_handle(void *handle, HMODULE self,
                                       LPCWSTR expected_path) {
    if (handle == NULL)
        return NULL;

    BOOL redirected = FALSE;
    WCHAR *loaded_path = (WCHAR *)malloc(MAX_PATH * sizeof(WCHAR));
    if (loaded_path) {
        loaded_path[0] = L'\0';
        GetModuleFileNameW((HMODULE)handle, loaded_path, MAX_PATH);
        LOG("  -> handle=%p (self=%p) path=%s", handle, (void *)self,
            loaded_path);
        if (expected_path != NULL && lstrcmpiW(loaded_path, expected_path) != 0)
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

    char_t *alt_name = (char_t *)malloc(
        (module_name_len + STR_LEN(ALT_POSTFIX)) * sizeof(char_t));
    strcat(strcpy(alt_name, module_name), ALT_POSTFIX);

    char_t *alt_full_path = get_full_path(alt_name);
    free(alt_name);

    LOG("Looking for original DLL from %s", alt_full_path);

    void *handle =
        check_proxy_handle(dlopen(alt_full_path, RTLD_LAZY), self, NULL);
    free(alt_full_path);

    WCHAR *sys_full_path = (WCHAR *)malloc((MAX_PATH + 32) * sizeof(WCHAR));
    if (sys_full_path) {
        sys_full_path[0] = L'\0';
        UINT sys_len = GetSystemDirectoryW(sys_full_path, MAX_PATH);
        if (sys_len > 0 && sys_len < MAX_PATH) {
            if (sys_full_path[sys_len - 1] != L'\\')
                lstrcatW(sys_full_path, L"\\");
            lstrcatW(sys_full_path, module_name);
            lstrcatW(sys_full_path, L".dll");
        } else {
            sys_full_path[0] = L'\0';
        }
    }

    if (handle == NULL && sys_full_path && sys_full_path[0] != L'\0') {
        LOG("Looking for original DLL from %s", sys_full_path);
        handle = check_proxy_handle(dlopen(sys_full_path, RTLD_LAZY), self,
                                    sys_full_path);
    }

    if (handle == NULL && sys_full_path && sys_full_path[0] != L'\0') {
        WCHAR *tmp_path = (WCHAR *)malloc((MAX_PATH + 64) * sizeof(WCHAR));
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
                handle = check_proxy_handle(LoadLibraryW(tmp_path), self, NULL);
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
