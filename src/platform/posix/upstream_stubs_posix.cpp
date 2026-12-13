/* upstream_stubs_posix.cpp - off Windows, the calls the game makes into the
 * subsystems that are Windows-only for now: the live ParamDB editor
 * (platform/param_editor.h), the modscripts (platform/modscript.h), the
 * add-on folders (platform/car_addons.h, dealer_addons.h, wheel_addons.h)
 * and the launcher's car picture maker's link (platform/car_picture_link.h).
 *
 * Their Windows sources use the Win32 file, profile and pipe calls directly;
 * until they are ported, each call here answers "none": no add-on, no
 * modscript, no editor, no link.  The game then runs as without those
 * folders and files. */
#include "platform/car_addons.h"
#include "platform/car_picture_link.h"
#include "platform/dealer_addons.h"
#include "platform/modscript.h"
#include "platform/param_editor.h"
#include "platform/wheel_addons.h"
#include "platform/os/fs.h"

#include <ctype.h>

#include <string>
#include <vector>

/* ---- the add-on cars: none ---- */
namespace car_addons {

const std::vector<Addon> &list()
{
    static const std::vector<Addon> none;
    return none;
}

/* (only ever asked for an add-on's text: there is none) */
std::string game_text(const std::string &utf8, bool, int *lost)
{
    if (lost != nullptr)
        *lost = 0;
    return utf8;
}

const std::wstring &thumbs_folder()
{
    static const std::wstring none;
    return none;
}

const std::wstring &mini_folder()
{
    static const std::wstring none;
    return none;
}

const std::wstring &dealerbg_folder()
{
    static const std::wstring none;
    return none;
}

const std::wstring &wheel_thumbs_folder()
{
    static const std::wstring none;
    return none;
}

bool file_there(const std::wstring &)
{
    return false;
}

} // namespace car_addons

/* ---- the dealer add-ons: none ---- */
namespace dealer_addons {

const std::vector<Region> &regions()
{
    static const std::vector<Region> none;
    return none;
}

const std::vector<Dealer> &dealers()
{
    static const std::vector<Dealer> none;
    return none;
}

const std::vector<Tuner> &tuners()
{
    static const std::vector<Tuner> none;
    return none;
}

const Tuner *tuner_of_brand(int)
{
    return nullptr;
}

std::string norm(const std::string &utf8)
{
    std::string s = utf8;
    for (char &c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

} // namespace dealer_addons

/* ---- the wheel add-ons: none ---- */
namespace wheel_addons {

const std::vector<Wheel> &wheels()
{
    static const std::vector<Wheel> none;
    return none;
}

const std::vector<Dealer> &dealers()
{
    static const std::vector<Dealer> none;
    return none;
}

bool script(modscript::Script *)
{
    return false;
}

int game_dealer_count()
{
    return 0;
}

const char *game_dealer_code(int)
{
    return "";
}

} // namespace wheel_addons

/* ---- the modscripts: none read, none applied ---- */
namespace modscript {

int Script::adds() const
{
    return 0;
}

int Script::removes() const
{
    return 0;
}

int Script::sets() const
{
    return 0;
}

bool read_text(const std::wstring &, std::string *out)
{
    out->clear();
    return false;
}

std::vector<Script> load_on(const std::wstring &)
{
    return {};
}

bool apply_bytes(std::string *, Database, const std::vector<Script> &, Scope, std::vector<Applied> *,
                 std::vector<std::pair<std::string, long long>> *, std::string *)
{
    return true;                        /* (no statement: the bytes unchanged) */
}

} // namespace modscript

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
