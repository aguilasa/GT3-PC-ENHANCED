/* win_wide_test.cpp - the Win32 wide-character calls off Windows
 * (src/platform/os/win_wide_posix.cpp), reached as a file written for
 * <windows.h> reaches them: through platform/os/win_compat.h alone.  Each
 * call is checked in a folder of its own under $TMPDIR (or /tmp), with a
 * name outside ASCII, and one line is printed per check: "<call> ok", or
 * "<call> FAILED: <what>".  The exit status is 0 only when every line is ok.
 *
 *   win_wide_test                the checks
 *   win_wide_test --plant <call> the same, with that call's check made to
 *                                fail (the control: the status must be 1) */
#include "platform/os/win_compat.h"

#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <string>
#include <vector>

namespace {

int g_failed = 0;
const char *g_plant = nullptr;

void report(const char *call, bool ok, const std::string &what = std::string())
{
    if (g_plant != nullptr && strcmp(g_plant, call) == 0)
        ok = !ok;
    if (ok) {
        printf("%s ok\n", call);
    } else {
        printf("%s FAILED: %s\n", call, what.empty() ? "(planted)" : what.c_str());
        g_failed++;
    }
}

std::string utf8(const std::wstring &w)
{
    std::string s(w.size() * 4 + 1, '\0');
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], (int)s.size(), nullptr, nullptr);
    s.resize(n > 0 ? (size_t)n : 0);
    return s;
}

/* a path for stdio: '/' for the '\\' the paths here are built with */
std::string sys(const std::wstring &path)
{
    std::string s = utf8(path);
    for (char &c : s)
        if (c == '\\')
            c = '/';
    return s;
}

/* a file's bytes written by stdio (not by the calls under test) */
bool put(const std::wstring &path, const std::string &bytes)
{
    FILE *f = fopen(sys(path).c_str(), "wb");
    if (f == nullptr)
        return false;
    const bool ok = fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    return fclose(f) == 0 && ok;
}

std::string get(const std::wstring &path)
{
    std::string s;
    FILE *f = fopen(sys(path).c_str(), "rb");
    if (f == nullptr)
        return s;
    char b[256];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0)
        s.append(b, n);
    fclose(f);
    return s;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "--plant") == 0)
        g_plant = argv[2];
    else if (argc != 1) {
        fprintf(stderr, "usage: win_wide_test [--plant <call>]\n");
        return 2;
    }

    /* ---- GetTempPathW: $TMPDIR (or /tmp) with '/' at the end ---- */
    const char *tmpdir = getenv("TMPDIR");
    std::string expect = tmpdir != nullptr && *tmpdir != 0 ? tmpdir : "/tmp";
    if (expect.back() != '/')
        expect += '/';
    wchar_t tmp[MAX_PATH + 1] = L"";
    const DWORD tn = GetTempPathW(MAX_PATH + 1, tmp);
    wchar_t small[2];
    const DWORD need = GetTempPathW(2, small);
    report("GetTempPathW", tn > 0 && utf8(tmp) == expect && need == tn + 1,
           "\"" + utf8(tmp) + "\", " + std::to_string(tn) + " / " + std::to_string(need) + " for \"" + expect + "\"");

    /* the folder of the checks, with a name outside ASCII */
    std::string dirTemplate = utf8(tmp) + "win_wide_test_\xC3\xA9_XXXXXX";
    if (mkdtemp(&dirTemplate[0]) == nullptr) {
        perror("mkdtemp");
        return 1;
    }
    /* (MultiByteToWideChar is checked below; fs::widen's twin here) */
    std::wstring dir;
    {
        const int n = MultiByteToWideChar(CP_UTF8, 0, dirTemplate.c_str(), -1, nullptr, 0);
        std::vector<wchar_t> w((size_t)(n > 0 ? n : 1));
        MultiByteToWideChar(CP_UTF8, 0, dirTemplate.c_str(), -1, w.data(), n);
        dir = w.data();
    }
    dir += L"\\";                           /* (a Windows separator, as the upstream files build paths) */

    /* ---- MultiByteToWideChar: CP_UTF8, CP_ACP (UTF-8 here), MB_ERR_INVALID_CHARS ---- */
    {
        const char text[] = "Caf\xC3\xA9 \xE3\x82\xAB";     /* Café カ */
        wchar_t w[16] = {};
        const int need8 = MultiByteToWideChar(CP_UTF8, 0, text, (int)strlen(text), nullptr, 0);
        const int got8 = MultiByteToWideChar(CP_UTF8, 0, text, (int)strlen(text), w, 16);
        const bool utf8ok = need8 == 6 && got8 == 6 && w[3] == 0xE9 && w[5] == 0x30AB;
        const int gotAcp = MultiByteToWideChar(CP_ACP, 0, text, -1, w, 16);     /* (with the 0) */
        const bool acpok = gotAcp == 7 && w[3] == 0xE9 && w[6] == 0;
        const char bad[] = "a\xFF" "b";
        const int strict = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bad, 3, nullptr, 0);
        const int lax = MultiByteToWideChar(CP_UTF8, 0, bad, 3, nullptr, 0);
        const int shortBuf = MultiByteToWideChar(CP_UTF8, 0, text, (int)strlen(text), w, 3);
        report("MultiByteToWideChar", utf8ok && acpok && strict == 0 && lax == 3 && shortBuf == 0,
               "utf8 " + std::to_string(need8) + "/" + std::to_string(got8) + ", acp " + std::to_string(gotAcp) +
                   ", invalid " + std::to_string(strict) + "/" + std::to_string(lax) + ", short " +
                   std::to_string(shortBuf));
    }

    /* ---- MultiByteToWideChar: code page 20932 (EUC-JP), and a pair it lacks ---- */
    {
        const char text[] = "a\xA4\xA2";                               /* a あ */
        wchar_t w[8] = {};
        const int need = MultiByteToWideChar(20932, MB_ERR_INVALID_CHARS, text, 3, nullptr, 0);
        const int got = MultiByteToWideChar(20932, MB_ERR_INVALID_CHARS, text, 3, w, 8);
        const char lead[] = "a\xA4";                                    /* a lead byte at the end */
        const int cut = MultiByteToWideChar(20932, 0, lead, 2, w + 4, 4);
        report("MultiByteToWideChar 20932", need == 2 && got == 2 && w[0] == L'a' && w[1] == 0x3042 && cut == 0,
               std::to_string(need) + "/" + std::to_string(got) + " characters, cut " + std::to_string(cut));
    }

    /* ---- WideCharToMultiByte: CP_ACP (UTF-8 here) with WC_NO_BEST_FIT_CHARS,
     * code page 20932 (EUC-JP) and a character it lacks ---- */
    {
        const wchar_t text[] = L"Caf\x00E9 \x30AB";                   /* Café カ */
        char b[16] = {};
        BOOL lossy = TRUE;
        const int got = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, text, 6, b, (int)sizeof(b), nullptr, &lossy);
        report("WideCharToMultiByte CP_ACP", got == 9 && lossy == FALSE && memcmp(b, "Caf\xC3\xA9 \xE3\x82\xAB", 9) == 0,
               std::to_string(got) + " bytes, lossy " + std::to_string(lossy));
    }
    {
        const wchar_t a = 0x3042;                                       /* あ: 0xA4 0xA2 */
        char b[8] = {};
        BOOL used = TRUE;
        const int got = WideCharToMultiByte(20932, 0, &a, 1, b, (int)sizeof(b), nullptr, &used);
        report("WideCharToMultiByte 20932", got == 2 && used == FALSE && (unsigned char)b[0] == 0xA4 &&
                                                (unsigned char)b[1] == 0xA2,
               std::to_string(got) + " bytes, used " + std::to_string(used));
    }
    {
        const wchar_t thai = 0x0E01;                                    /* ก: not in code page 20932 */
        char b[8] = {};
        BOOL used = FALSE;
        const int got = WideCharToMultiByte(20932, 0, &thai, 1, b, (int)sizeof(b), nullptr, &used);
        report("WideCharToMultiByte 20932 lacking", got == 1 && used == TRUE && b[0] == '?',
               std::to_string(got) + " bytes, used " + std::to_string(used));
    }

    /* ---- CreateFileW, GetFileSizeEx, ReadFile, CloseHandle ---- */
    const std::wstring data = dir + L"data_\x00E9.txt";
    const std::string bytes = "line one\nline two\n";
    if (!put(data, bytes)) {
        printf("setup FAILED: %s\n", utf8(data).c_str());
        return 1;
    }
    /* (found in another case, as the game's data needs) */
    HANDLE f = CreateFileW((dir + L"DATA_\x00E9.TXT").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE none = CreateFileW((dir + L"missing.txt").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              0, nullptr);
    report("CreateFileW", f != INVALID_HANDLE_VALUE && f != nullptr && none == INVALID_HANDLE_VALUE,
           "a file there: " + std::string(f != INVALID_HANDLE_VALUE ? "open" : "not open") + ", one missing: " +
               (none == INVALID_HANDLE_VALUE ? "not open" : "open"));

    LARGE_INTEGER size = {};
    const BOOL sized = GetFileSizeEx(f, &size);
    report("GetFileSizeEx", sized && size.QuadPart == (LONGLONG)bytes.size(),
           std::to_string((long long)size.QuadPart) + " for " + std::to_string(bytes.size()));

    std::string read((size_t)bytes.size() + 8, '\0');
    DWORD got = 0, atEnd = 99;
    const BOOL r1 = ReadFile(f, &read[0], (DWORD)read.size(), &got, nullptr);
    const BOOL r2 = ReadFile(f, &read[0], 4, &atEnd, nullptr);
    OVERLAPPED at = {};
    at.Offset = 5;
    char word[3] = {};
    DWORD gotAt = 0;
    const BOOL r3 = ReadFile(f, word, 3, &gotAt, &at);
    read.resize(got);
    report("ReadFile", r1 && got == bytes.size() && read == bytes && r2 && atEnd == 0 && r3 && gotAt == 3 &&
                           memcmp(word, "one", 3) == 0,
           "read " + std::to_string(got) + ", at the end " + std::to_string(atEnd) + ", at 5: " +
               std::string(word, gotAt));

    const BOOL closed = CloseHandle(f);
    const BOOL closedInvalid = CloseHandle(INVALID_HANDLE_VALUE);
    const BOOL closedNull = CloseHandle(nullptr);
    report("CloseHandle", closed && !closedInvalid && !closedNull,
           std::to_string(closed) + "/" + std::to_string(closedInvalid) + "/" + std::to_string(closedNull));

    /* ---- GetFileAttributesW ---- */
    const DWORD fa = GetFileAttributesW(data.c_str());
    const DWORD da = GetFileAttributesW(dir.c_str());
    const DWORD ma = GetFileAttributesW((dir + L"missing.txt").c_str());
    report("GetFileAttributesW",
           fa != INVALID_FILE_ATTRIBUTES && !(fa & FILE_ATTRIBUTE_DIRECTORY) && da != INVALID_FILE_ATTRIBUTES &&
               (da & FILE_ATTRIBUTE_DIRECTORY) && ma == INVALID_FILE_ATTRIBUTES,
           std::to_string(fa) + "/" + std::to_string(da) + "/" + std::to_string(ma));

    /* ---- WIN32_FIND_DATAW, FindFirstFileW, FindNextFileW, FindClose ---- */
    put(dir + L"b.TXT", "b");
    put(dir + L"a.txt", "aa");
    put(dir + L"c.bin", "c");
    put(dir + L".hidden.txt", "h");
    {
        WIN32_FIND_DATAW fd;
        std::vector<std::string> names;
        bool sizes = true, attrs = true;
        HANDLE h = FindFirstFileW((dir + L"*.txt").c_str(), &fd);
        const bool first = h != INVALID_HANDLE_VALUE;
        if (first) {
            do {
                names.push_back(utf8(fd.cFileName));
                if (names.back() == "a.txt")
                    sizes = sizes && fd.nFileSizeLow == 2 && fd.nFileSizeHigh == 0;
                if (names.back() == ".hidden.txt")
                    attrs = attrs && (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN);
                else
                    attrs = attrs && !(fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_DIRECTORY));
            } while (FindNextFileW(h, &fd));
        }
        std::string list;
        for (const std::string &n : names)
            list += n + " ";
        /* NTFS' order (by the upper case), the pattern without case */
        const std::string want = ".hidden.txt a.txt b.TXT data_\xC3\xA9.txt ";
        report("WIN32_FIND_DATAW", first && sizes && attrs, "sizes " + std::to_string(sizes) + ", attributes " +
                                                                std::to_string(attrs));
        report("FindFirstFileW", first && list == want, "\"" + list + "\" for \"" + want + "\"");
        HANDLE missing = FindFirstFileW((dir + L"*.none").c_str(), &fd);
        WIN32_FIND_DATAW fd2;
        HANDLE again = FindFirstFileW((dir + L"c.*").c_str(), &fd2);
        const BOOL nextAfterOne = again != INVALID_HANDLE_VALUE ? FindNextFileW(again, &fd2) : TRUE;
        report("FindNextFileW", names.size() == 4 && missing == INVALID_HANDLE_VALUE && again != INVALID_HANDLE_VALUE &&
                                    !nextAfterOne,
               std::to_string(names.size()) + " names; a second search's next: " + std::to_string(nextAfterOne));
        const BOOL fc1 = first ? FindClose(h) : FALSE;
        const BOOL fc2 = again != INVALID_HANDLE_VALUE ? FindClose(again) : FALSE;
        report("FindClose", fc1 && fc2 && !FindClose(INVALID_HANDLE_VALUE),
               std::to_string(fc1) + "/" + std::to_string(fc2));
    }

    /* ---- WIN32_FIND_DATAA, FindFirstFileA, FindNextFileA: the same search,
     * the names in UTF-8 ---- */
    {
        WIN32_FIND_DATAA fd;
        std::vector<std::string> names;
        bool sizes = true, attrs = true;
        HANDLE h = FindFirstFileA((utf8(dir) + "*.TXT").c_str(), &fd);
        const bool first = h != INVALID_HANDLE_VALUE;
        if (first) {
            do {
                names.push_back(fd.cFileName);
                if (names.back() == "a.txt")
                    sizes = sizes && fd.nFileSizeLow == 2 && fd.nFileSizeHigh == 0;
                if (names.back() == ".hidden.txt")
                    attrs = attrs && (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN);
                else
                    attrs = attrs && !(fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_DIRECTORY));
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        std::string list;
        for (const std::string &n : names)
            list += n + " ";
        const std::string want = ".hidden.txt a.txt b.TXT data_\xC3\xA9.txt ";
        report("WIN32_FIND_DATAA", first && sizes && attrs, "sizes " + std::to_string(sizes) + ", attributes " +
                                                                std::to_string(attrs));
        report("FindFirstFileA", first && list == want &&
                                     FindFirstFileA((utf8(dir) + "*.none").c_str(), &fd) == INVALID_HANDLE_VALUE,
               "\"" + list + "\" for \"" + want + "\"");
        report("FindNextFileA", names.size() == 4 && !FindNextFileA(INVALID_HANDLE_VALUE, &fd),
               std::to_string(names.size()) + " names");
    }

    /* ---- FindFirstFileA: a name longer than MAX_PATH - 1 bytes in UTF-8,
     * cut before the character that byte MAX_PATH - 1 falls inside.  A name
     * on disk has at most 255 bytes, so the long one comes from bytes that are
     * not UTF-8: each is U+FFFD in the search (3 bytes), and "cut__" puts
     * byte 259 on the third byte of one ---- */
    {
        const std::string prefix = "cut__";
        const std::string raw = prefix + std::string(250, '\xFF');       /* (255 bytes on disk) */
        std::string full = prefix;                                       /* the name the search gives */
        for (size_t i = prefix.size(); i < raw.size(); i++)
            full += "\xEF\xBF\xBD";
        const std::string onDisk = dirTemplate + "/" + raw;
        FILE *lf = fopen(onDisk.c_str(), "wb");
        const bool made = lf != nullptr && fclose(lf) == 0;
        const size_t cutAt = (size_t)MAX_PATH - 1;
        const bool straddles = full.size() > cutAt && ((unsigned char)full[cutAt] & 0xC0u) == 0x80u;
        WIN32_FIND_DATAA fd;
        HANDLE h = made ? FindFirstFileA((utf8(dir) + prefix + "*").c_str(), &fd) : INVALID_HANDLE_VALUE;
        std::string got;
        if (h != INVALID_HANDLE_VALUE) {
            got = fd.cFileName;
            FindClose(h);
        }
        /* valid UTF-8: every sequence whole (lead byte, then its continuation bytes) */
        bool valid = true;
        for (size_t i = 0; i < got.size() && valid;) {
            const unsigned char c = (unsigned char)got[i];
            const size_t k = c < 0x80 ? 1 : (c & 0xE0u) == 0xC0u ? 2 : (c & 0xF0u) == 0xE0u ? 3 : (c & 0xF8u) == 0xF0u ? 4 : 0;
            valid = k > 0 && i + k <= got.size();
            for (size_t j = 1; valid && j < k; j++)
                valid = ((unsigned char)got[i + j] & 0xC0u) == 0x80u;
            i += k > 0 ? k : 1;
        }
        const bool prefixOk = full.compare(0, got.size(), got) == 0;
        /* (the longest whole-character prefix within MAX_PATH - 1 bytes) */
        const size_t want = prefix.size() + (cutAt - prefix.size()) / 3 * 3;
        report("FindFirstFileA", made && straddles && h != INVALID_HANDLE_VALUE && valid && prefixOk &&
                                     got.size() == want,
               "long name: made " + std::to_string(made) + ", straddles " + std::to_string(straddles) + ", " +
                   std::to_string(got.size()) + " bytes for " + std::to_string(want) + ", valid UTF-8 " +
                   std::to_string(valid) + ", prefix " + std::to_string(prefixOk));
        unlink(onDisk.c_str());
    }

    /* ---- DeleteFileW ---- */
    const BOOL del = DeleteFileW((dir + L"C.BIN").c_str());
    const BOOL delAgain = DeleteFileW((dir + L"c.bin").c_str());
    report("DeleteFileW", del && !delAgain && GetFileAttributesW((dir + L"c.bin").c_str()) == INVALID_FILE_ATTRIBUTES,
           std::to_string(del) + "/" + std::to_string(delAgain));

    /* ---- GetFullPathNameW: absolute, "." and ".." taken away, real case ---- */
    {
        wchar_t full[MAX_PATH * 2] = L"";
        LPWSTR part = nullptr;
        const std::wstring asked = dir + L"sub\\..\\.\\A.TXT";
        const DWORD n = GetFullPathNameW(asked.c_str(), MAX_PATH * 2, full, &part);
        const std::string want = dirTemplate + "/a.txt";
        wchar_t one[2];
        const DWORD need2 = GetFullPathNameW(asked.c_str(), 2, one, nullptr);
        report("GetFullPathNameW", n == wcslen(full) && utf8(full) == want && part != nullptr &&
                                       utf8(part) == "a.txt" && need2 == n + 1,
               "\"" + utf8(full) + "\" for \"" + want + "\"");
    }

    /* ---- WritePrivateProfileStringW, GetPrivateProfileStringW ---- */
    {
        const std::wstring ini = dir + L"settings_\x00E9.ini";
        const BOOL w1 = WritePrivateProfileStringW(L"ModScripts", L"caf\x00E9", L"on", ini.c_str());
        const BOOL w2 = WritePrivateProfileStringW(L"ModScripts", L"other", L"value \x30AB", ini.c_str());
        const BOOL w3 = WritePrivateProfileStringW(L"Gone", L"k", L"v", ini.c_str());
        const BOOL w4 = WritePrivateProfileStringW(L"Gone", nullptr, nullptr, ini.c_str());   /* (the section removed) */
        const std::string text = get(ini);
        const bool written = w1 && w2 && w3 && w4 && text.find("[ModScripts]") != std::string::npos &&
                             text.find("caf\xC3\xA9=on") != std::string::npos &&
                             text.find("other=value \xE3\x82\xAB") != std::string::npos &&
                             text.find("[Gone]") == std::string::npos;
        report("WritePrivateProfileStringW", written, "the file: \"" + text + "\"");

        wchar_t v[16] = L"";
        const DWORD n1 = GetPrivateProfileStringW(L"modscripts", L"CAF\x00C9", L"off", v, 16, ini.c_str());
        const bool caseless = n1 == 2 && wcscmp(v, L"on") == 0;   /* (names without case: ASCII only, É is not é) */
        const DWORD n2 = GetPrivateProfileStringW(L"modscripts", L"caf\x00E9", L"off", v, 16, ini.c_str());
        const bool found = n2 == 2 && wcscmp(v, L"on") == 0;
        const DWORD n3 = GetPrivateProfileStringW(L"ModScripts", L"missing", L"off  ", v, 16, ini.c_str());
        const bool def = n3 == 3 && wcscmp(v, L"off") == 0;
        const DWORD n4 = GetPrivateProfileStringW(L"ModScripts", L"other", L"", v, 16, ini.c_str());
        const bool wide = n4 == 7 && v[6] == 0x30AB;
        wchar_t cut[4];
        const DWORD n5 = GetPrivateProfileStringW(L"ModScripts", L"other", L"", cut, 4, ini.c_str());
        const bool cutOk = n5 == 3 && wcscmp(cut, L"val") == 0;
        wchar_t keys[32];
        const DWORD n6 = GetPrivateProfileStringW(L"ModScripts", nullptr, L"", keys, 32, ini.c_str());
        const bool list = n6 == 11 && wcscmp(keys, L"caf\x00E9") == 0 && wcscmp(keys + 5, L"other") == 0 &&
                          keys[11] == 0;
        report("GetPrivateProfileStringW", !caseless && found && def && wide && cutOk && list,
               std::to_string(n1) + "/" + std::to_string(n2) + "/" + std::to_string(n3) + "/" + std::to_string(n4) +
                   "/" + std::to_string(n5) + "/" + std::to_string(n6));
    }

    /* ---- _wcsicmp, _stricmp, _strnicmp, _strtoi64, _strtoui64 ---- */
    report("_wcsicmp", _wcsicmp(L"On", L"oN") == 0 && _wcsicmp(L"a", L"B") < 0 && _wcsicmp(L"off", L"on") != 0);
    report("_wcsnicmp", _wcsnicmp(L"PARAMDB_us.db", L"paramdb", 7) == 0 && _wcsnicmp(L"Ab", L"aC", 1) == 0 &&
                            _wcsnicmp(L"param", L"PARSE", 4) != 0 && _wcsnicmp(L"a", L"B", 1) < 0);
    report("_stricmp", _stricmp("Paramdb.DB", "paramdb.db") == 0 && _stricmp("a", "B") < 0);
    report("_strnicmp", _strnicmp("PARAMDB_us.db", "paramdb", 7) == 0 && _strnicmp("param", "parse", 4) != 0);
    {
        char *e = nullptr;
        const long long a = _strtoi64("-9000000000", &e, 10);
        const bool i64 = a == -9000000000LL && *e == 0 && _strtoi64("7fffffffffffffff", nullptr, 16) == 0x7fffffffffffffffLL;
        report("_strtoi64", i64);
        const unsigned long long b = _strtoui64("ffffffffffffffff", &e, 16);
        report("_strtoui64", b == 0xffffffffffffffffULL && *e == 0);
    }

    /* ---- GetEnvironmentVariableW ---- */
    {
        setenv("WIN_WIDE_TEST_VAR", "caf\xC3\xA9", 1);
        unsetenv("WIN_WIDE_TEST_NONE");
        wchar_t v[MAX_PATH];
        const DWORD n = GetEnvironmentVariableW(L"WIN_WIDE_TEST_VAR", v, MAX_PATH);
        wchar_t one[2];
        const DWORD need2 = GetEnvironmentVariableW(L"WIN_WIDE_TEST_VAR", one, 2);
        const DWORD missing = GetEnvironmentVariableW(L"WIN_WIDE_TEST_NONE", v, MAX_PATH);
        report("GetEnvironmentVariableW", n == 4 && wcscmp(v, L"caf\x00E9") == 0 && need2 == 5 && missing == 0,
               std::to_string(n) + "/" + std::to_string(need2) + "/" + std::to_string(missing));
    }

    /* ---- GetCurrentProcessId ---- */
    report("GetCurrentProcessId", GetCurrentProcessId() == (DWORD)getpid() && GetCurrentProcessId() != 0);

    /* ---- WaitForSingleObject: on a handle that can be waited on (a
     * win_wide::Object of the test's), a timeout, and the handles that
     * cannot (a file, none, the pseudo handles) ---- */
    {
        struct Signal : win_wide::Object {
            bool set = false;
            DWORD wait(DWORD) override { return set ? WAIT_OBJECT_0 : WAIT_TIMEOUT; }
        };
        Signal *s = new Signal;
        HANDLE h = win_wide::handle_of(s);
        const DWORD before = WaitForSingleObject(h, 0);
        s->set = true;
        const DWORD after = WaitForSingleObject(h, INFINITE);
        HANDLE file = CreateFileW(data.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        const DWORD onFile = WaitForSingleObject(file, 0);
        CloseHandle(file);
        const DWORD onNone = WaitForSingleObject(INVALID_HANDLE_VALUE, 0);
        const DWORD onPseudo = WaitForSingleObject((HANDLE)(intptr_t)-2, 0);
        const BOOL closedObject = CloseHandle(h);
        report("WaitForSingleObject",
               before == WAIT_TIMEOUT && after == WAIT_OBJECT_0 && onFile == WAIT_FAILED && onNone == WAIT_FAILED &&
                   onPseudo == WAIT_FAILED && closedObject,
               std::to_string(before) + "/" + std::to_string(after) + "/" + std::to_string(onFile) + "/" +
                   std::to_string(onNone) + "/" + std::to_string(onPseudo));
    }

    /* ---- OpenProcess (SYNCHRONIZE): a child running, then ended (a zombie
     * until reaped, as a crashed game's process is gone); this process; an
     * id no process has; another access ---- */
    {
        const pid_t child = fork();
        if (child == 0) {
            pause();
            _exit(0);
        }
        HANDLE p = child > 0 ? OpenProcess(SYNCHRONIZE, FALSE, (DWORD)child) : nullptr;
        const DWORD running = p != nullptr ? WaitForSingleObject(p, 20) : WAIT_FAILED;
        if (child > 0)
            kill(child, SIGKILL);
        const DWORD ended = p != nullptr ? WaitForSingleObject(p, 2000) : WAIT_FAILED;
        const BOOL closedP = p != nullptr ? CloseHandle(p) : FALSE;
        HANDLE afterEnd = child > 0 ? OpenProcess(SYNCHRONIZE, FALSE, (DWORD)child) : nullptr;
        if (child > 0)
            waitpid(child, nullptr, 0);
        HANDLE self = OpenProcess(SYNCHRONIZE, FALSE, GetCurrentProcessId());
        const DWORD selfWait = self != nullptr ? WaitForSingleObject(self, 0) : WAIT_FAILED;
        if (self != nullptr)
            CloseHandle(self);
        HANDLE gone = child > 0 ? OpenProcess(SYNCHRONIZE, FALSE, (DWORD)child) : nullptr;
        HANDLE other = OpenProcess(0x0400 /* PROCESS_QUERY_INFORMATION */, FALSE, GetCurrentProcessId());
        report("OpenProcess",
               p != nullptr && running == WAIT_TIMEOUT && ended == WAIT_OBJECT_0 && closedP && afterEnd == nullptr &&
                   self != nullptr && selfWait == WAIT_TIMEOUT && gone == nullptr && other == nullptr,
               "child " + std::string(p != nullptr ? "opened" : "not opened") + ", running " +
                   std::to_string(running) + ", ended " + std::to_string(ended) + ", reopened after its end " +
                   (afterEnd != nullptr ? "opened" : "not opened") + "; self " + std::to_string(selfWait) +
                   "; reaped " + (gone != nullptr ? "opened" : "not opened") + "; other access " +
                   (other != nullptr ? "opened" : "not opened"));
    }

    /* ---- GetTickCount: milliseconds of a monotonic clock ---- */
    {
        const DWORD t0 = GetTickCount();
        usleep(50 * 1000);
        const DWORD dt = GetTickCount() - t0;
        report("GetTickCount", dt >= 45 && dt < 2000, std::to_string(dt) + " ms for a 50 ms sleep");
    }

    /* the folder removed */
    {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do
                DeleteFileW((dir + fd.cFileName).c_str());
            while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        rmdir(dirTemplate.c_str());
    }

    return g_failed == 0 ? 0 : 1;
}
