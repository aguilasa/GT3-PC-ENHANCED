/* addon_folders_test: where an engine's add-ons are (src/platform/addon_folders.h)
 * on the POSIX side - [Addons] Folder absolute ("/.."), from the ini's own
 * folder ("..\main"), empty and missing (the ini's own folder).  Exits 0 when
 * every check passes, 1 otherwise (each failure is printed). */
#include "platform/os/fs.h"
#include "platform/addon_folders.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <string>

namespace {

int g_failures;

#define CHECK_STR(got, want)                                                        \
    do {                                                                            \
        const std::string g_ = (got), w_ = (want);                                  \
        if (g_ != w_) {                                                             \
            fprintf(stderr, "%s:%d: FAIL: %s\n  got:  [%s]\n  want: [%s]\n",       \
                    __FILE__, __LINE__, #got, g_.c_str(), w_.c_str());              \
            g_failures++;                                                           \
        }                                                                           \
    } while (0)

/* The ini written with `body' and its base() as UTF-8. */
std::string base_of(const std::string &ini, const char *body)
{
    FILE *f = fopen(ini.c_str(), "w");
    if (f == nullptr) {
        perror(ini.c_str());
        exit(1);
    }
    fputs(body, f);
    fclose(f);
    return fs::narrow(addon_folders::base(fs::widen(ini)));
}

} // namespace

int main()
{
    const char *t = getenv("TMPDIR");
    std::string tmpl = std::string(t != nullptr && *t != 0 ? t : "/tmp") + "/addon_folders_test.XXXXXX";
    if (mkdtemp(&tmpl[0]) == nullptr) {
        perror("mkdtemp");
        return 1;
    }
    const std::string dir = tmpl;
    const std::string eng = dir + "/eng";
    const std::string abs = dir + "/abs";
    if (!fs::make_dir(eng) || !fs::make_dir(abs)) {
        fprintf(stderr, "cannot make %s, %s\n", eng.c_str(), abs.c_str());
        return 1;
    }
    const std::string ini = eng + "/gt3pc_engine.ini";

    /* absolute POSIX path: itself, not joined to the ini's folder */
    CHECK_STR(base_of(ini, ("[Addons]\nFolder=" + abs + "\n").c_str()), abs + "\\");
    /* from the ini's own folder, Windows-style */
    CHECK_STR(base_of(ini, "[Addons]\nFolder=..\\main\n"), dir + "/main\\");
    CHECK_STR(base_of(ini, "[Addons]\nFolder=sub\n"), eng + "/sub\\");
    /* empty, and no key: the ini's own folder */
    CHECK_STR(base_of(ini, "[Addons]\nFolder=\n"), eng + "/");
    CHECK_STR(base_of(ini, "[Other]\nKey=1\n"), eng + "/");

    unlink(ini.c_str());
    rmdir(abs.c_str());
    rmdir(eng.c_str());
    rmdir(dir.c_str());

    if (g_failures != 0) {
        fprintf(stderr, "addon_folders_test: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("addon_folders_test: all checks passed\n");
    return 0;
}
