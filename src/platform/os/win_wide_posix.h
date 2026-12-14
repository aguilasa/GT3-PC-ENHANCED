/* win_wide_posix.h - the Win32 wide-character ("W") calls off Windows: files,
 * folder searches, the INI files, text, the process and its handles, with the
 * Windows names, types and meanings, over the platform layer's files
 * (platform/os/fs.h; win_wide_posix.cpp).  win_compat.h includes it, so a file
 * written for <windows.h> that uses these calls builds here by including
 * platform/os/win_compat.h instead.  Windows has the real calls; nothing here
 * is built there.
 *
 * What differs from Windows:
 *   - wchar_t is UTF-32 here, and every path or text crosses to the platform
 *     layer as UTF-8 (fs::widen, fs::narrow); the narrow text of CP_ACP is
 *     UTF-8 too, as the platform layer's native text is (fs.h);
 *   - WideCharToMultiByte also writes code page 20932 (EUC-JP, eucjp.h),
 *     and MultiByteToWideChar reads it (a byte it lacks: always 0);
 *   - paths: '\' and '/' both separate their parts, and a part that exists
 *     with another case is found (fs.h);
 *   - the find calls list the folder whole and give the names matching the
 *     pattern ('*' and '?', without case) in NTFS' order (by their upper
 *     case), never "." or ".."; a name starting with '.' is hidden
 *     (FILE_ATTRIBUTE_HIDDEN); the "A" find calls give the same names in
 *     UTF-8;
 *   - OpenProcess only opens a process to wait for its end (SYNCHRONIZE),
 *     the wait a poll of its id;
 *   - GetTempPathW: $TMPDIR, else /tmp, with '/' at the end;
 *   - the INI calls are ini_posix.h's "A" calls on the UTF-8 of the names and
 *     values, the file's path as the other calls take it ('\' or '/');
 *   - a HANDLE of these calls (and of the renderer's threads and events,
 *     engine/pgl/native/pgl_win32.h) is a win_wide::Object: CloseHandle and
 *     WaitForSingleObject act on any of them.
 *
 * Already in win_compat.h, which this header comes with: GetTickCount,
 * _stricmp, _strnicmp, _strtoi64, _strtoui64, HANDLE, MAX_PATH, CP_ACP and
 * CP_UTF8.
 *
 * DXVK-native's <windows.h> (the Direct3D headers' types) may come first in a
 * file: what it defines (LARGE_INTEGER, INVALID_HANDLE_VALUE, the WAIT_
 * values) is then taken from it. */
#ifndef PLATFORM_OS_WIN_WIDE_POSIX_H
#define PLATFORM_OS_WIN_WIDE_POSIX_H

#ifndef _WIN32

#include "platform/os/win_compat.h"

#include <stdint.h>
#include <wchar.h>

/* ---- types ---- */
#ifndef MIDL_INTERFACE                      /* (DXVK-native's windows_base.h has its own) */
typedef union _LARGE_INTEGER {
    struct {
        DWORD LowPart;
        LONG HighPart;
    };
    LONGLONG QuadPart;
} LARGE_INTEGER;
#endif

typedef struct _FILETIME {
    DWORD dwLowDateTime;
    DWORD dwHighDateTime;
} FILETIME;

/* (the offset of a positional ReadFile; the read is synchronous) */
typedef struct _OVERLAPPED {
    uintptr_t Internal;
    uintptr_t InternalHigh;
    DWORD Offset;
    DWORD OffsetHigh;
    HANDLE hEvent;
} OVERLAPPED;

typedef struct _WIN32_FIND_DATAW {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD nFileSizeHigh;
    DWORD nFileSizeLow;
    DWORD dwReserved0;
    DWORD dwReserved1;
    wchar_t cFileName[MAX_PATH];
    wchar_t cAlternateFileName[14];
} WIN32_FIND_DATAW;

/* (the "A" find calls' names: UTF-8, as the other narrow text here) */
typedef struct _WIN32_FIND_DATAA {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD nFileSizeHigh;
    DWORD nFileSizeLow;
    DWORD dwReserved0;
    DWORD dwReserved1;
    char cFileName[MAX_PATH];
    char cAlternateFileName[14];
} WIN32_FIND_DATAA;

/* ---- values ---- */
#ifndef INVALID_HANDLE_VALUE
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#endif
#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#endif

#define FILE_ATTRIBUTE_READONLY      0x00000001u
#define FILE_ATTRIBUTE_HIDDEN        0x00000002u
#define FILE_ATTRIBUTE_SYSTEM        0x00000004u
#define FILE_ATTRIBUTE_DIRECTORY     0x00000010u
#define FILE_ATTRIBUTE_ARCHIVE       0x00000020u
#define FILE_ATTRIBUTE_NORMAL        0x00000080u
#define FILE_ATTRIBUTE_REPARSE_POINT 0x00000400u

#define GENERIC_READ  0x80000000u
#define GENERIC_WRITE 0x40000000u

#define FILE_SHARE_READ   0x00000001u
#define FILE_SHARE_WRITE  0x00000002u
#define FILE_SHARE_DELETE 0x00000004u

#ifndef SYNCHRONIZE
#define SYNCHRONIZE 0x00100000u
#endif

#define CREATE_NEW        1
#define CREATE_ALWAYS     2
#define OPEN_EXISTING     3
#define OPEN_ALWAYS       4
#define TRUNCATE_EXISTING 5

#define FILE_FLAG_RANDOM_ACCESS   0x10000000u
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000u

#define MB_ERR_INVALID_CHARS 0x00000008u
#define WC_NO_BEST_FIT_CHARS 0x00000400u

#ifndef INFINITE
#define INFINITE 0xFFFFFFFFu
#endif
#ifndef WAIT_OBJECT_0
#define WAIT_OBJECT_0 0
#endif
#ifndef WAIT_TIMEOUT
#define WAIT_TIMEOUT 0x00000102
#endif
#ifndef WAIT_FAILED
#define WAIT_FAILED 0xffffffff
#endif

/* ---- text ---- */
#define _wcsicmp wcscasecmp
#define _wcsnicmp wcsncasecmp

/* CP_UTF8 and CP_ACP (both UTF-8 here); MB_ERR_INVALID_CHARS: 0 for text
 * that is not UTF-8.  Code page 20932 (EUC-JP, eucjp.h) as with
 * MB_ERR_INVALID_CHARS, flag or not: 0 for a byte or a pair it has no
 * character for, or a lead byte at the end. */
int MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR s, int n, LPWSTR out, int out_n);
/* CP_UTF8 and CP_ACP (both UTF-8 here: every character has its bytes, a
 * surrogate or a value past U+10FFFF is written U+FFFD); code page 20932
 * (EUC-JP, eucjp.h), where a character it lacks is written def[0] (no def:
 * '?') and *used_def set TRUE.  Exact characters only, with or without
 * WC_NO_BEST_FIT_CHARS.  0 for another code page or a short buffer. */
int WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR w, int wn, LPSTR out, int n, LPCSTR def, BOOL *used_def);

/* ---- files ---- */
HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD share, void *security, DWORD disposition, DWORD flags,
                   HANDLE templ);
/* overlapped: read at its offset (the file's position unchanged), else at
 * the position; *got 0 at the end, with TRUE */
BOOL ReadFile(HANDLE h, void *buf, DWORD bytes, DWORD *got, OVERLAPPED *overlapped);
BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER *size);
BOOL DeleteFileW(LPCWSTR path);
DWORD GetFileAttributesW(LPCWSTR path);

/* ---- folder searches ---- */
HANDLE FindFirstFileW(LPCWSTR pattern, WIN32_FIND_DATAW *fd);
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW *fd);
/* the "W" calls' search, its names in UTF-8 (one cut at MAX_PATH - 1 bytes
 * ends before the character it would split) */
HANDLE FindFirstFileA(LPCSTR pattern, WIN32_FIND_DATAA *fd);
BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA *fd);
BOOL FindClose(HANDLE h);

/* ---- names ---- */
DWORD GetFullPathNameW(LPCWSTR path, DWORD size, LPWSTR buf, LPWSTR *file_part);
DWORD GetTempPathW(DWORD size, LPWSTR buf);

/* ---- INI files (ini_posix.h's semantics) ---- */
DWORD GetPrivateProfileStringW(LPCWSTR section, LPCWSTR key, LPCWSTR def, LPWSTR out, DWORD size, LPCWSTR file);
BOOL WritePrivateProfileStringW(LPCWSTR section, LPCWSTR key, LPCWSTR value, LPCWSTR file);

/* ---- the process, the handles ---- */
DWORD GetEnvironmentVariableW(LPCWSTR name, LPWSTR buf, DWORD size);
DWORD GetCurrentProcessId(void);
/* Another process, to wait for its end (SYNCHRONIZE only; another access
 * is refused): nullptr when no running process has that id (a zombie has
 * ended).  WaitForSingleObject on it polls the id every 10 ms: WAIT_OBJECT_0
 * once it is no running process. */
HANDLE OpenProcess(DWORD access, BOOL inherit, DWORD pid);
/* WAIT_OBJECT_0, WAIT_TIMEOUT, or WAIT_FAILED for a handle that cannot be
 * waited on (a file, a search, a pseudo handle). */
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
BOOL CloseHandle(HANDLE h);

#ifdef __cplusplus

namespace fs {
class File;
}

namespace win_wide {

struct Search;

/* What a HANDLE of these calls points to.  CloseHandle calls close(),
 * WaitForSingleObject wait(); a kind of handle made elsewhere (the
 * renderer's threads and events) derives from it and is handed out as an
 * Object * turned into a HANDLE. */
struct Object {
    virtual ~Object() {}
    /* closed: the object deleted (or kept while it is still in use) */
    virtual BOOL close()
    {
        delete this;
        return TRUE;
    }
    virtual DWORD wait(DWORD ms)
    {
        (void)ms;
        return WAIT_FAILED;
    }
    /* CreateFileW's file, FindFirstFileW's search; nullptr for other kinds */
    virtual fs::File *file() { return nullptr; }
    virtual Search *search() { return nullptr; }
};

/* The object of a HANDLE; nullptr for none, INVALID_HANDLE_VALUE and the
 * pseudo handles (GetCurrentProcess' -1, GetCurrentThread's -2). */
Object *object_of(HANDLE h);
inline HANDLE handle_of(Object *o)
{
    return o;
}
/* The open file of a CreateFileW handle; nullptr for anything else. */
fs::File *file_of(HANDLE h);

} // namespace win_wide

#endif /* __cplusplus */

#endif /* !_WIN32 */

#endif /* PLATFORM_OS_WIN_WIDE_POSIX_H */
