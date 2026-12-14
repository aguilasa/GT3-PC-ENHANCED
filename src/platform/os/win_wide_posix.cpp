/* win_wide_posix.cpp - the Win32 wide-character calls off Windows
 * (win_wide_posix.h), over the platform layer's files (platform/os/fs.h). */
#include "platform/os/win_wide_posix.h"

#include "platform/os/eucjp.h"
#include "platform/os/fs.h"
#include "platform/os/ini_posix.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

namespace win_wide {

/* ---- the handles ---- */

Object *object_of(HANDLE h)
{
    const intptr_t v = reinterpret_cast<intptr_t>(h);
    if (v == 0 || v == -1 || v == -2)
        return nullptr;
    return static_cast<Object *>(h);
}

namespace {

struct FileObject : Object {
    fs::File f;
    fs::File *file() override { return &f; }
};

} // namespace

fs::File *file_of(HANDLE h)
{
    Object *o = object_of(h);
    return o != nullptr ? o->file() : nullptr;
}

/* ---- the find calls ---- */

struct Found {
    std::wstring name;
    fs::Stat st;
};

struct Search {
    std::vector<Found> found;
    size_t next = 0;
};

namespace {

struct SearchObject : Object {
    Search s;
    Search *search() override { return &s; }
};

std::string path_of(LPCWSTR w)
{
    return w != nullptr ? fs::narrow(std::wstring(w)) : std::string();
}

void put_time(fs::Time t, FILETIME *ft)
{
    ft->dwLowDateTime = (DWORD)(uint64_t)t;
    ft->dwHighDateTime = (DWORD)((uint64_t)t >> 32);
}

DWORD attributes_of(const std::string &name, const fs::Stat &st)
{
    DWORD a = st.dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_ARCHIVE;
    if (st.hidden || (!name.empty() && name[0] == '.'))
        a |= FILE_ATTRIBUTE_HIDDEN;
    return a;
}

wchar_t upper(wchar_t c)
{
    return c >= L'a' && c <= L'z' ? (wchar_t)(c - L'a' + L'A') : c;
}

/* `name` matches the pattern `mask` ('*' any run, '?' one character),
 * without case (ASCII letters). */
bool matches(const wchar_t *mask, const wchar_t *name)
{
    const wchar_t *star = nullptr, *after = nullptr;
    while (*name) {
        if (*mask == L'*') {
            star = mask++;
            after = name;
        } else if (*mask == L'?' || (*mask && upper(*mask) == upper(*name))) {
            mask++;
            name++;
        } else if (star != nullptr) {
            mask = star + 1;
            name = ++after;
        } else {
            return false;
        }
    }
    while (*mask == L'*')
        mask++;
    return *mask == 0;
}

/* (NTFS' order of a folder's names: by their upper case) */
bool before(const std::wstring &a, const std::wstring &b)
{
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; i++) {
        const wchar_t x = upper(a[i]), y = upper(b[i]);
        if (x != y)
            return (uint32_t)x < (uint32_t)y;
    }
    return a.size() < b.size();
}

void fill(const Found &f, WIN32_FIND_DATAW *fd)
{
    *fd = WIN32_FIND_DATAW{};
    fd->dwFileAttributes = attributes_of(fs::narrow(f.name), f.st);
    put_time(f.st.create, &fd->ftCreationTime);
    put_time(f.st.modify, &fd->ftLastAccessTime);
    put_time(f.st.modify, &fd->ftLastWriteTime);
    fd->nFileSizeHigh = (DWORD)(f.st.size >> 32);
    fd->nFileSizeLow = (DWORD)f.st.size;
    const size_t n = std::min(f.name.size(), (size_t)MAX_PATH - 1);
    std::copy(f.name.begin(), f.name.begin() + (ptrdiff_t)n, fd->cFileName);
    fd->cFileName[n] = 0;
}

Search *search_of(HANDLE h)
{
    Object *o = object_of(h);
    return o != nullptr ? o->search() : nullptr;
}

/* A wide copy of `w` into buf (size characters with the final 0): its
 * length, else the size it needs (with the 0), as the Windows calls count. */
DWORD put_wide(const std::wstring &w, LPWSTR buf, DWORD size)
{
    if (buf == nullptr || w.size() + 1 > size)
        return (DWORD)w.size() + 1;
    std::copy(w.begin(), w.end(), buf);
    buf[w.size()] = 0;
    return (DWORD)w.size();
}

} // namespace
} // namespace win_wide

using namespace win_wide;

/* ---- text ---- */

int MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR s, int n, LPWSTR out, int out_n)
{
    const bool eucJp = cp == 20932;
    if ((cp != CP_UTF8 && cp != CP_ACP && !eucJp) || s == nullptr || out_n < 0)
        return 0;
    std::string text = n < 0 ? std::string(s, strlen(s) + 1) : std::string(s, (size_t)n);
    std::wstring w;
    if (eucJp) {
        std::u32string u;
        if (!eucjp::decode(text.data(), text.size(), &u))
            return 0;                       /* ERROR_NO_UNICODE_TRANSLATION */
        w.assign(u.begin(), u.end());
    } else {
        if ((flags & MB_ERR_INVALID_CHARS) && !fs::valid_utf8(text))
            return 0;                       /* ERROR_NO_UNICODE_TRANSLATION */
        w = fs::widen(text);
    }
    if (out_n == 0)
        return (int)w.size();
    if ((int)w.size() > out_n)
        return 0;                           /* ERROR_INSUFFICIENT_BUFFER */
    std::copy(w.begin(), w.end(), out);
    return (int)w.size();
}

int WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR w, int wn, LPSTR out, int n, LPCSTR def, BOOL *used_def)
{
    (void)flags;
    if (used_def != nullptr)
        *used_def = FALSE;
    const bool eucJp = cp == 20932;
    if ((cp != CP_UTF8 && cp != CP_ACP && !eucJp) || w == nullptr || n < 0)
        return 0;
    const int count = wn < 0 ? (int)wcslen(w) + 1 : wn;
    int len = 0;
    for (int i = 0; i < count; i++) {
        uint32_t c = (uint32_t)w[i];
        char b[4];
        int k;
        if (eucJp) {
            k = eucjp::encode_char((char32_t)c, b);
            if (k == 0) {
                b[0] = def != nullptr ? def[0] : '?';
                k = 1;
                if (used_def != nullptr)
                    *used_def = TRUE;
            }
        } else {
            if (c > 0x10FFFFu || (c >= 0xD800u && c <= 0xDFFFu))
                c = 0xFFFDu;
            if (c < 0x80u) {
                b[0] = (char)c;
                k = 1;
            } else if (c < 0x800u) {
                b[0] = (char)(0xC0u | (c >> 6));
                b[1] = (char)(0x80u | (c & 0x3Fu));
                k = 2;
            } else if (c < 0x10000u) {
                b[0] = (char)(0xE0u | (c >> 12));
                b[1] = (char)(0x80u | ((c >> 6) & 0x3Fu));
                b[2] = (char)(0x80u | (c & 0x3Fu));
                k = 3;
            } else {
                b[0] = (char)(0xF0u | (c >> 18));
                b[1] = (char)(0x80u | ((c >> 12) & 0x3Fu));
                b[2] = (char)(0x80u | ((c >> 6) & 0x3Fu));
                b[3] = (char)(0x80u | (c & 0x3Fu));
                k = 4;
            }
        }
        if (n != 0) {
            if (len + k > n)
                return 0;                   /* ERROR_INSUFFICIENT_BUFFER */
            std::copy(b, b + k, out + len);
        }
        len += k;
    }
    return len;
}

/* ---- files ---- */

HANDLE CreateFileW(LPCWSTR path, DWORD access, DWORD share, void *, DWORD disposition, DWORD flags, HANDLE)
{
    const std::string p = path_of(path);
    unsigned a = 0;
    if (access & GENERIC_READ)
        a |= fs::kRead;
    if (access & GENERIC_WRITE)
        a |= fs::kWrite;
    fs::Create how = fs::Create::open_existing;
    switch (disposition) {
    case CREATE_NEW:
        if (fs::exists(p)) {
            /* never over a file that is there, as Windows; the error (EEXIST)
             * from a folder asked for in its place */
            fs::make_dir(p);
            return INVALID_HANDLE_VALUE;
        }
        how = fs::Create::open_always;
        break;
    case CREATE_ALWAYS: how = fs::Create::create_always; break;
    case OPEN_ALWAYS: how = fs::Create::open_always; break;
    case TRUNCATE_EXISTING: how = fs::Create::truncate_existing; break;
    default: break;
    }
    unsigned s = 0;
    if (share & FILE_SHARE_READ)
        s |= fs::kShareRead;
    if (share & FILE_SHARE_WRITE)
        s |= fs::kShareWrite;
    if (share & FILE_SHARE_DELETE)
        s |= fs::kShareDelete;
    unsigned hint = fs::kNoHint;
    if (flags & FILE_FLAG_SEQUENTIAL_SCAN)
        hint |= fs::kSequential;
    if (flags & FILE_FLAG_RANDOM_ACCESS)
        hint |= fs::kRandomAccess;
    FileObject *f = new FileObject;
    if (!f->f.open(p, a, how, s, hint)) {
        delete f;
        return INVALID_HANDLE_VALUE;
    }
    return handle_of(f);
}

BOOL ReadFile(HANDLE h, void *buf, DWORD bytes, DWORD *got, OVERLAPPED *overlapped)
{
    const fs::File *f = file_of(h);
    if (got != nullptr)
        *got = 0;
    if (f == nullptr)
        return FALSE;
    uint8_t *p = static_cast<uint8_t *>(buf);
    uint64_t at = overlapped != nullptr ? ((uint64_t)overlapped->OffsetHigh << 32 | overlapped->Offset) : 0;
    DWORD done = 0;
    while (done < bytes) {
        /* (fs reads at most what an int counts) */
        const uint32_t n = std::min<uint32_t>(bytes - done, 1u << 30);
        const int r = overlapped != nullptr ? f->read_at(at + done, p + done, n) : f->read(p + done, n);
        if (r < 0)
            return FALSE;
        done += (DWORD)r;
        if ((uint32_t)r < n)
            break;                          /* the end */
    }
    if (got != nullptr)
        *got = done;
    return TRUE;
}

BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER *size)
{
    const fs::File *f = file_of(h);
    const int64_t n = f != nullptr ? f->size() : -1;
    if (n < 0)
        return FALSE;
    size->QuadPart = n;
    return TRUE;
}

BOOL DeleteFileW(LPCWSTR path)
{
    return fs::remove_file(path_of(path)) ? TRUE : FALSE;
}

DWORD GetFileAttributesW(LPCWSTR path)
{
    const std::string p = path_of(path);
    fs::Stat st;
    if (!fs::stat(p, &st))
        return INVALID_FILE_ATTRIBUTES;
    const size_t slash = p.find_last_of("\\/");
    return attributes_of(slash == std::string::npos ? p : p.substr(slash + 1), st);
}

/* ---- folder searches ---- */

HANDLE FindFirstFileW(LPCWSTR pattern, WIN32_FIND_DATAW *fd)
{
    const std::wstring p = pattern != nullptr ? pattern : L"";
    const size_t slash = p.find_last_of(L"\\/");
    const std::wstring dir = slash == std::wstring::npos ? std::wstring(L".") : p.substr(0, slash + 1);
    const std::wstring mask = slash == std::wstring::npos ? p : p.substr(slash + 1);
    std::vector<fs::Entry> entries;
    if (mask.empty() || !fs::list(fs::narrow(dir), &entries))
        return INVALID_HANDLE_VALUE;
    SearchObject *o = new SearchObject;
    Search &s = o->s;
    for (const fs::Entry &e : entries) {
        std::wstring name = fs::widen(e.name);
        if (matches(mask.c_str(), name.c_str()))
            s.found.push_back({std::move(name), e.st});
    }
    if (s.found.empty()) {
        delete o;
        fs::Stat none;
        fs::stat(fs::narrow(p), &none);     /* (the error of a name not there) */
        return INVALID_HANDLE_VALUE;
    }
    std::sort(s.found.begin(), s.found.end(), [](const Found &a, const Found &b) { return before(a.name, b.name); });
    fill(s.found[s.next++], fd);
    return handle_of(o);
}

BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW *fd)
{
    Search *s = search_of(h);
    if (s == nullptr || s->next >= s->found.size())
        return FALSE;
    fill(s->found[s->next++], fd);
    return TRUE;
}

namespace {

/* fd's fields, the name in UTF-8 cut at a character's start */
void narrow_found(const WIN32_FIND_DATAW &w, WIN32_FIND_DATAA *fd)
{
    *fd = WIN32_FIND_DATAA{};
    fd->dwFileAttributes = w.dwFileAttributes;
    fd->ftCreationTime = w.ftCreationTime;
    fd->ftLastAccessTime = w.ftLastAccessTime;
    fd->ftLastWriteTime = w.ftLastWriteTime;
    fd->nFileSizeHigh = w.nFileSizeHigh;
    fd->nFileSizeLow = w.nFileSizeLow;
    const std::string name = fs::narrow(std::wstring(w.cFileName));
    size_t n = std::min(name.size(), (size_t)MAX_PATH - 1);
    while (n > 0 && n < name.size() && ((unsigned char)name[n] & 0xC0u) == 0x80u)
        n--;                                /* (not inside a character) */
    std::copy(name.begin(), name.begin() + (ptrdiff_t)n, fd->cFileName);
    fd->cFileName[n] = 0;
}

} // namespace

HANDLE FindFirstFileA(LPCSTR pattern, WIN32_FIND_DATAA *fd)
{
    WIN32_FIND_DATAW w;
    HANDLE h = FindFirstFileW(fs::widen(pattern != nullptr ? pattern : "").c_str(), &w);
    if (h != INVALID_HANDLE_VALUE)
        narrow_found(w, fd);
    return h;
}

BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA *fd)
{
    WIN32_FIND_DATAW w;
    if (!FindNextFileW(h, &w))
        return FALSE;
    narrow_found(w, fd);
    return TRUE;
}

BOOL FindClose(HANDLE h)
{
    if (search_of(h) == nullptr)
        return FALSE;
    return object_of(h)->close();
}

/* ---- names ---- */

DWORD GetFullPathNameW(LPCWSTR path, DWORD size, LPWSTR buf, LPWSTR *file_part)
{
    std::wstring full = fs::widen(fs::full_path(path_of(path)));
    if (file_part != nullptr)
        *file_part = nullptr;
    if (full.size() + 1 > size)
        return (DWORD)full.size() + 1;
    std::copy(full.begin(), full.end(), buf);
    buf[full.size()] = 0;
    if (file_part != nullptr) {
        const size_t slash = full.find_last_of(L'/');
        if (slash != std::wstring::npos && slash + 1 < full.size())
            *file_part = buf + slash + 1;
    }
    return (DWORD)full.size();
}

DWORD GetTempPathW(DWORD size, LPWSTR buf)
{
    const char *t = getenv("TMPDIR");
    std::string dir = t != nullptr && *t != 0 ? t : "/tmp";
    if (dir.back() != '/')
        dir += '/';
    return put_wide(fs::widen(dir), buf, size);
}

/* ---- INI files ---- */

DWORD GetPrivateProfileStringW(LPCWSTR section, LPCWSTR key, LPCWSTR def, LPWSTR out, DWORD size, LPCWSTR file)
{
    if (out == nullptr || size == 0)
        return 0;
    const std::string s = path_of(section), k = path_of(key), d = path_of(def), f = fs::system_path(path_of(file));
    /* the "A" call into a buffer that holds it all (a cut there is not the
     * caller's cut: the characters are counted here) */
    std::vector<char> a(4096);
    DWORD n;
    for (;;) {
        n = GetPrivateProfileStringA(section != nullptr ? s.c_str() : nullptr, key != nullptr ? k.c_str() : nullptr,
                                     def != nullptr ? d.c_str() : nullptr, a.data(), (DWORD)a.size(), f.c_str());
        if (n + 2 < a.size() || a.size() >= (1u << 28))
            break;
        a.resize(a.size() * 2);
    }
    const bool list = section == nullptr || key == nullptr;
    if (!list) {
        const std::wstring w = fs::widen(std::string(a.data(), n));
        const size_t cut = std::min(w.size(), (size_t)size - 1);
        std::copy(w.begin(), w.begin() + (ptrdiff_t)cut, out);
        out[cut] = 0;
        return (DWORD)cut;
    }
    /* a list: NUL-separated names, a second NUL at the end; cut: size - 2 */
    std::wstring w;
    for (size_t i = 0; i < n;) {
        const size_t len = strlen(a.data() + i);
        w += fs::widen(std::string(a.data() + i, len));
        w += L'\0';
        i += len + 1;
    }
    if (size < 2) {
        out[0] = 0;
        return 0;
    }
    if (w.size() + 1 > size) {
        std::copy(w.begin(), w.begin() + (ptrdiff_t)(size - 2), out);
        out[size - 2] = 0;
        out[size - 1] = 0;
        return size - 2;
    }
    std::copy(w.begin(), w.end(), out);
    out[w.size()] = 0;
    if (w.empty())
        out[1] = 0;
    return (DWORD)w.size();
}

BOOL WritePrivateProfileStringW(LPCWSTR section, LPCWSTR key, LPCWSTR value, LPCWSTR file)
{
    const std::string s = path_of(section), k = path_of(key), v = path_of(value), f = fs::system_path(path_of(file));
    return WritePrivateProfileStringA(section != nullptr ? s.c_str() : nullptr, key != nullptr ? k.c_str() : nullptr,
                                      value != nullptr ? v.c_str() : nullptr, f.c_str());
}

/* ---- the process, the handles ---- */

DWORD GetEnvironmentVariableW(LPCWSTR name, LPWSTR buf, DWORD size)
{
    const char *v = name != nullptr ? getenv(path_of(name).c_str()) : nullptr;
    if (v == nullptr)
        return 0;                           /* ERROR_ENVVAR_NOT_FOUND */
    return put_wide(fs::widen(v), buf, size);
}

DWORD GetCurrentProcessId(void)
{
    return (DWORD)getpid();
}

namespace {

/* the id is a process that has not ended: there (kill's signal 0 reaches it,
 * or is refused it: another user's), and not a zombie */
bool process_alive(pid_t pid)
{
    if (kill(pid, 0) != 0 && errno != EPERM)
        return false;
    char path[64];
    snprintf(path, sizeof(path), "/proc/%ld/stat", (long)pid);
    FILE *f = fopen(path, "r");
    if (f == nullptr)
        return true;                        /* (no /proc: kill's answer) */
    char line[512];
    const size_t n = fread(line, 1, sizeof(line) - 1, f);
    fclose(f);
    line[n] = 0;
    /* "pid (name) S ...": the state after the name's last ')' */
    const char *close = strrchr(line, ')');
    return close == nullptr || close[1] != ' ' || close[2] != 'Z';
}

struct ProcessObject : Object {
    pid_t pid;
    explicit ProcessObject(pid_t p) : pid(p) {}
    DWORD wait(DWORD ms) override
    {
        const uint64_t t0 = GetTickCount64();
        for (;;) {
            if (!process_alive(pid))
                return WAIT_OBJECT_0;
            if (ms != INFINITE && GetTickCount64() - t0 >= ms)
                return WAIT_TIMEOUT;
            usleep(10000);
        }
    }
};

} // namespace

HANDLE OpenProcess(DWORD access, BOOL, DWORD pid)
{
    if (access != SYNCHRONIZE || (pid_t)pid <= 0 || !process_alive((pid_t)pid)) {
        errno = access != SYNCHRONIZE ? EACCES : ESRCH;
        return nullptr;
    }
    return handle_of(new ProcessObject((pid_t)pid));
}

DWORD WaitForSingleObject(HANDLE h, DWORD ms)
{
    Object *o = object_of(h);
    return o != nullptr ? o->wait(ms) : WAIT_FAILED;
}

BOOL CloseHandle(HANDLE h)
{
    Object *o = object_of(h);
    return o != nullptr ? o->close() : FALSE;
}
