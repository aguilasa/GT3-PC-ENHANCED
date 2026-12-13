/* win32_posix.h - the Win32 file calls of the launcher's installer
 * (install.cpp, disc_files.cpp and the conversions: music, gameconf,
 * databases, stills, image_packs) off Windows, with the Windows names, types
 * and meanings, over the platform layer's files (platform/os/fs.h:
 * '\' read as '/', the parts of a path matched without case).  Windows
 * includes <windows.h> in its place; nothing here is built there.
 *
 * The calls the game uses too (CreateFileW, ReadFile, the find calls,
 * GetFileAttributesW, DeleteFileW, GetFullPathNameW, MultiByteToWideChar,
 * CloseHandle...) and their types and values are the platform layer's,
 * platform/os/win_wide_posix.h (through win_compat.h); this header adds the
 * installer's own.
 *
 * What differs from Windows (see also win_wide_posix.h):
 *   - GetLastError is the platform layer's last error (fs::last_error: an
 *     errno value), which util::system_error_text turns into text; the
 *     ERROR_ names the callers compare with are the errno values of
 *     fs::error_held (POSIX has no sharing locks: a file another program
 *     holds open does not stop a rename or a delete);
 *   - SetFileAttributesW changes nothing (no read-only attribute here). */
#pragma once

#ifndef _WIN32

#include "platform/os/win_compat.h"

/* (what <windows.h> brings in with it and the callers use) */
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

/* ---- types ---- */
typedef intptr_t LONG_PTR;

typedef union _ULARGE_INTEGER {
    struct {
        DWORD LowPart;
        DWORD HighPart;
    };
    ULONGLONG QuadPart;
} ULARGE_INTEGER;

typedef struct _WIN32_FILE_ATTRIBUTE_DATA {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD nFileSizeHigh;
    DWORD nFileSizeLow;
} WIN32_FILE_ATTRIBUTE_DATA;

typedef enum _FINDEX_INFO_LEVELS { FindExInfoStandard, FindExInfoBasic } FINDEX_INFO_LEVELS;
typedef enum _FINDEX_SEARCH_OPS {
    FindExSearchNameMatch,
    FindExSearchLimitToDirectories,
    FindExSearchLimitToDevices
} FINDEX_SEARCH_OPS;
typedef enum _GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard } GET_FILEEX_INFO_LEVELS;

/* ---- values ---- */
#define MOVEFILE_REPLACE_EXISTING 0x00000001u
#define MOVEFILE_WRITE_THROUGH    0x00000008u

#define FIND_FIRST_EX_LARGE_FETCH 0x00000002u

#define WC_NO_BEST_FIT_CHARS 0x00000400u

/* (errno values: what fs::error_held takes for a file another program
 * holds, and the end of a file) */
#define ERROR_SHARING_VIOLATION EBUSY
#define ERROR_ACCESS_DENIED     ETXTBSY
#define ERROR_HANDLE_EOF        ENODATA

/* ---- the calls (win32_posix.cpp) ---- */
DWORD GetLastError();

BOOL WriteFile(HANDLE h, const void *buf, DWORD bytes, DWORD *put, OVERLAPPED *overlapped);

HANDLE FindFirstFileExW(LPCWSTR pattern, FINDEX_INFO_LEVELS level, void *fd, FINDEX_SEARCH_OPS op, void *filter,
                        DWORD flags);

BOOL GetFileAttributesExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS level, void *data);
BOOL SetFileAttributesW(LPCWSTR path, DWORD attributes);

BOOL RemoveDirectoryW(LPCWSTR path);
BOOL MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags);
BOOL CopyFileW(LPCWSTR from, LPCWSTR to, BOOL fail_if_exists);

BOOL GetDiskFreeSpaceExW(LPCWSTR path, ULARGE_INTEGER *avail, ULARGE_INTEGER *total, ULARGE_INTEGER *free_bytes);

#endif /* !_WIN32 */
