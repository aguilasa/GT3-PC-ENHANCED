/* win32_posix.cpp - the Win32 file calls of the launcher's installer off
 * Windows (win32_posix.h), over the platform layer's files (platform/os/fs.h);
 * the ones the game uses too are platform/os/win_wide_posix.cpp's. */
#ifndef _FILE_OFFSET_BITS
#define _FILE_OFFSET_BITS 64                /* (i686: the free space of a large disk) */
#endif

#include "win32_posix.h"

#include "platform/os/fs.h"

#include <string.h>
#include <sys/statvfs.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

std::string path_of(LPCWSTR w)
{
    return w != nullptr ? fs::narrow(std::wstring(w)) : std::string();
}

void put_time(fs::Time t, FILETIME *ft)
{
    ft->dwLowDateTime = (DWORD)(uint64_t)t;
    ft->dwHighDateTime = (DWORD)((uint64_t)t >> 32);
}

} // namespace

DWORD GetLastError()
{
    return (DWORD)fs::last_error();
}

BOOL WriteFile(HANDLE h, const void *buf, DWORD bytes, DWORD *put, OVERLAPPED *overlapped)
{
    const fs::File *f = win_wide::file_of(h);
    if (put != nullptr)
        *put = 0;
    if (f == nullptr)
        return FALSE;
    const uint8_t *p = static_cast<const uint8_t *>(buf);
    uint64_t at = overlapped != nullptr ? ((uint64_t)overlapped->OffsetHigh << 32 | overlapped->Offset) : 0;
    DWORD done = 0;
    while (done < bytes) {
        const uint32_t n = std::min<uint32_t>(bytes - done, 1u << 30);
        const int r = overlapped != nullptr ? f->write_at(at + done, p + done, n) : f->write(p + done, n);
        if (r <= 0)
            return FALSE;
        done += (DWORD)r;
    }
    if (put != nullptr)
        *put = done;
    return TRUE;
}

HANDLE FindFirstFileExW(LPCWSTR pattern, FINDEX_INFO_LEVELS, void *fd, FINDEX_SEARCH_OPS, void *, DWORD)
{
    return FindFirstFileW(pattern, static_cast<WIN32_FIND_DATAW *>(fd));
}

BOOL GetFileAttributesExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS, void *data)
{
    const DWORD attributes = GetFileAttributesW(path);
    fs::Stat st;
    if (attributes == INVALID_FILE_ATTRIBUTES || !fs::stat(path_of(path), &st))
        return FALSE;
    WIN32_FILE_ATTRIBUTE_DATA *a = static_cast<WIN32_FILE_ATTRIBUTE_DATA *>(data);
    a->dwFileAttributes = attributes;
    put_time(st.create, &a->ftCreationTime);
    put_time(st.modify, &a->ftLastAccessTime);
    put_time(st.modify, &a->ftLastWriteTime);
    a->nFileSizeHigh = (DWORD)(st.size >> 32);
    a->nFileSizeLow = (DWORD)st.size;
    return TRUE;
}

BOOL SetFileAttributesW(LPCWSTR path, DWORD)
{
    return fs::exists(path_of(path)) ? TRUE : FALSE;
}

BOOL RemoveDirectoryW(LPCWSTR path)
{
    return fs::remove_dir(path_of(path)) ? TRUE : FALSE;
}

BOOL MoveFileExW(LPCWSTR from, LPCWSTR to, DWORD flags)
{
    const std::string a = path_of(from), b = path_of(to);
    return ((flags & MOVEFILE_REPLACE_EXISTING) ? fs::rename_replace(a, b) : fs::rename(a, b)) ? TRUE : FALSE;
}

BOOL CopyFileW(LPCWSTR from, LPCWSTR to, BOOL fail_if_exists)
{
    std::string bytes;
    if (!fs::read_file(path_of(from), &bytes))
        return FALSE;
    HANDLE h = CreateFileW(to, GENERIC_WRITE, 0, nullptr, fail_if_exists ? CREATE_NEW : CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return FALSE;
    DWORD put = 0;
    const BOOL ok = WriteFile(h, bytes.data(), (DWORD)bytes.size(), &put, nullptr) && put == bytes.size();
    CloseHandle(h);
    if (!ok)
        fs::remove_file(path_of(to));
    return ok;
}

BOOL GetDiskFreeSpaceExW(LPCWSTR path, ULARGE_INTEGER *avail, ULARGE_INTEGER *total, ULARGE_INTEGER *free_bytes)
{
    struct statvfs v;
    if (statvfs(fs::system_path(path_of(path)).c_str(), &v) != 0)
        return FALSE;
    const ULONGLONG unit = v.f_frsize != 0 ? (ULONGLONG)v.f_frsize : (ULONGLONG)v.f_bsize;
    if (avail != nullptr)
        avail->QuadPart = (ULONGLONG)v.f_bavail * unit;
    if (total != nullptr)
        total->QuadPart = (ULONGLONG)v.f_blocks * unit;
    if (free_bytes != nullptr)
        free_bytes->QuadPart = (ULONGLONG)v.f_bfree * unit;
    return TRUE;
}
