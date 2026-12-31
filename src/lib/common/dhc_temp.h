/* SPDX-License-Identifier: MIT */
#ifndef DHC_TEMP_H
#define DHC_TEMP_H

#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <stdint.h>
#include <wchar.h>
#endif

/* Benchmarks and tests need a seekable scratch stream. Some Windows CRTs
 * implement tmpfile() in the drive root, which is often read-only. */
static inline FILE *dhc_temp_stream(void)
{
#ifdef _WIN32
    WCHAR path[MAX_PATH + 64];
    DWORD n = GetTempPathW(MAX_PATH + 1, path);
    if (!n || n > MAX_PATH) return NULL;
    for (unsigned i = 0; i < 32; ++i) {
        int count = swprintf(path + n, 64, L"dhc-%08lx-%08lx-%08lx-%u.tmp",
                             GetCurrentProcessId(), GetCurrentThreadId(), GetTickCount(), i);
        if (count < 0 || count >= 64) return NULL;
        HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE | DELETE, 0, NULL,
                                   CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
                                   NULL);
        if (file == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_EXISTS) continue;
            return NULL;
        }
        int fd = _open_osfhandle((intptr_t)file, _O_RDWR | _O_BINARY | _O_NOINHERIT);
        if (fd < 0) {
            CloseHandle(file);
            return NULL;
        }
        FILE *stream = _fdopen(fd, "w+b");
        if (!stream) _close(fd);
        return stream;
    }
    return NULL;
#else
    return tmpfile();
#endif
}
#endif
