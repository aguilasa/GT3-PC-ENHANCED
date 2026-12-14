/* upstream_stubs_posix.cpp - off Windows, the calls the game makes into the
 * subsystem that is Windows-only for now: the launcher's car picture maker's
 * link (platform/car_picture_link.h).
 *
 * Its Windows source uses the Win32 calls directly; until it is ported, each
 * call here answers "none": no link.  The game then runs as without it. */
#include "platform/car_picture_link.h"
#include "platform/os/fs.h"

#include <string>

/* ---- the car picture maker's link: never opened ---- */
namespace car_picture_link {

bool read(std::string *line)
{
    line->clear();
    return false;
}

void write(const std::string &)
{
}

std::wstring wide(const std::string &utf8)
{
    return fs::widen(utf8);
}

std::string game_text(const std::string &s)
{
    return s;
}

} // namespace car_picture_link
