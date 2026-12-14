/* upstream_stubs_posix.cpp - off Windows, the calls the game makes into the
 * subsystems that are Windows-only for now: the live ParamDB editor
 * (platform/param_editor.h) and the launcher's car picture maker's link
 * (platform/car_picture_link.h).
 *
 * Their Windows sources use the Win32 calls directly; until
 * they are ported, each call here answers "none": no editor, no link.  The
 * game then runs as without them. */
#include "platform/car_picture_link.h"
#include "platform/param_editor.h"
#include "platform/os/fs.h"

#include <string>

/* ---- the live ParamDB editor: not there ---- */
namespace param_editor {

void set_backend(const Backend *)
{
}

void apply_modscripts()
{
}

void present(ID3D11RenderTargetView *)
{
}

} // namespace param_editor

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
