/* car_picture_link.cpp - the car picture maker's pipes (car_picture_link.h).
 *
 * Off Windows the pipes are file descriptors (inherited, in decimal on the
 * command line where Windows has its HANDLE values), read and written with
 * read and write. */
#include "platform/car_picture_link.h"
#include "platform/log.h"

#include "platform/os/win_compat.h"

#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace car_picture_link {
namespace {

#ifdef _WIN32
HANDLE g_in = INVALID_HANDLE_VALUE, g_out = INVALID_HANDLE_VALUE;
#else
int g_in = -1, g_out = -1;
#endif
char g_buf[4096];
DWORD g_have = 0, g_at = 0;

#ifndef _WIN32
/* A file descriptor of the command line: a decimal number of an open one. */
int fd_arg(const char *text)
{
    char *end = nullptr;
    errno = 0;
    const long v = strtol(text, &end, 10);
    if (end == text || *end != 0 || errno != 0 || v < 0 || v > 0x7fffffff)
        return -1;
    return fcntl((int)v, F_GETFD) == -1 ? -1 : (int)v;
}
#endif

/* Windows-1252's 0x80 .. 0x9F (the menu layouts' punctuation after 0x80). */
const wchar_t kCp1252[32] = {0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                             0x2039, 0x0152, 0,      0x017D, 0,      0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                             0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178};
constexpr UINT kEucJp = 20932;

std::string narrow(const std::wstring &w)
{
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(n > 0 ? n : 0), '\0');
    if (n > 0)
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

} // namespace

bool wanted(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], kArg) == 0)
            return true;
    return false;
}

bool open(int argc, char **argv)
{
    for (int i = 1; i + 2 < argc; i++) {
        if (strcmp(argv[i], kArg) != 0)
            continue;
#ifdef _WIN32
        g_in = (HANDLE)(uintptr_t)strtoull(argv[i + 1], nullptr, 10);
        g_out = (HANDLE)(uintptr_t)strtoull(argv[i + 2], nullptr, 10);
        DWORD flags = 0;
        if (g_in == nullptr || g_out == nullptr || !GetHandleInformation(g_in, &flags) ||
            !GetHandleInformation(g_out, &flags)) {
            g_in = g_out = INVALID_HANDLE_VALUE;
            return false;
        }
#else
        g_in = fd_arg(argv[i + 1]);
        g_out = fd_arg(argv[i + 2]);
        if (g_in < 0 || g_out < 0) {
            g_in = g_out = -1;
            return false;
        }
        /* the launcher's end gone: write fails (EPIPE), as WriteFile does */
        signal(SIGPIPE, SIG_IGN);
        /* (neither goes on to a program this one starts) */
        fcntl(g_in, F_SETFD, FD_CLOEXEC);
        fcntl(g_out, F_SETFD, FD_CLOEXEC);
#endif
        return true;
    }
    return false;
}

bool read(std::string *line)
{
    line->clear();
#ifdef _WIN32
    if (g_in == INVALID_HANDLE_VALUE)
        return false;
#else
    if (g_in < 0)
        return false;
#endif
    for (;;) {
        while (g_at < g_have) {
            const char c = g_buf[g_at++];
            if (c == '\n') {
                if (!line->empty() && line->back() == '\r')
                    line->pop_back();
                return true;
            }
            *line += c;
        }
        g_at = g_have = 0;
#ifdef _WIN32
        if (!ReadFile(g_in, g_buf, sizeof(g_buf), &g_have, nullptr) || g_have == 0)
            return false;
#else
        ssize_t got;
        do
            got = ::read(g_in, g_buf, sizeof(g_buf));
        while (got < 0 && errno == EINTR);
        if (got <= 0)
            return false;
        g_have = (DWORD)got;
#endif
    }
}

void write(const std::string &line)
{
    pclog::write("car pictures: > %.300s", line.c_str());
#ifdef _WIN32
    if (g_out == INVALID_HANDLE_VALUE)
        return;
#else
    if (g_out < 0)
        return;
#endif
    const std::string out = line + "\n";
    size_t at = 0;
    while (at < out.size()) {
#ifdef _WIN32
        DWORD done = 0;
        if (!WriteFile(g_out, out.data() + at, (DWORD)(out.size() - at), &done, nullptr) || done == 0)
            return;
#else
        const ssize_t done = ::write(g_out, out.data() + at, out.size() - at);
        if (done < 0 && errno == EINTR)
            continue;
        if (done <= 0)
            return;
#endif
        at += (size_t)done;
    }
}

std::wstring wide(const std::string &utf8)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), nullptr, 0);
    std::wstring w((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0)
        MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), &w[0], n);
    return w;
}

std::string game_text(const std::string &s)
{
    bool ascii = true;
    for (const char c : s)
        if ((unsigned char)c >= 0x80)
            ascii = false;
    if (ascii || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), (int)s.size(), nullptr, 0) > 0)
        return s;
    std::wstring w;
    for (size_t i = 0; i < s.size(); i++) {
        const unsigned char c = (unsigned char)s[i];
        if (c < 0x80) {
            w += (wchar_t)c;
        } else if (c == 0x81 && i + 1 < s.size() && (unsigned char)s[i + 1] >= 0xA0) {
            w += (wchar_t)(unsigned char)s[++i];
        } else if (c == 0x80 && i + 1 < s.size() && (unsigned char)s[i + 1] >= 0x80 && (unsigned char)s[i + 1] < 0xA0 &&
                   kCp1252[(unsigned char)s[i + 1] - 0x80] != 0) {
            w += kCp1252[(unsigned char)s[++i] - 0x80];
        } else if (i + 1 < s.size()) {
            wchar_t out[4];
            const int n = MultiByteToWideChar(kEucJp, MB_ERR_INVALID_CHARS, s.c_str() + i, 2, out, 4);
            if (n > 0) {
                w.append(out, (size_t)n);
                i++;
            } else {
                w += (wchar_t)c;            /* (Latin-1) */
            }
        } else {
            w += (wchar_t)c;
        }
    }
    return narrow(w);
}

} // namespace car_picture_link
