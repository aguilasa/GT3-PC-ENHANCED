/* tuning_osd.cpp - the tuning advisor's panel (tuning_osd.h).  No original:
 * new PC code, Linux only. */
#include "platform/tuning_osd.h"
#include "game/app/pc_tuning_advisor.h"     /* pc_tuning_advisor_request */
#include "platform/log.h"
#include "platform/overlay.h"
#include "platform/paths.h"
#include "platform/settings.h"
#include "platform/settings_menu.h"
#include "platform/ui_text.h"
#include "platform/os/win_compat.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string.h>

namespace tuning_osd {
namespace {

using Clock = std::chrono::steady_clock;

/* A GT mode menu frame this recent: the menus run (a race, a demo or the
 * arcade menus leave it older). */
constexpr auto kLive = std::chrono::milliseconds(250);
/* Opened by its key and no GT mode menu frame for this long: the menus are
 * gone (the panel then closes and lets the keys go). */
constexpr auto kGone = std::chrono::milliseconds(2000);

const char kUnavailable[] = N_("TUNING ADVISOR UNAVAILABLE - ONLY IN THE GT MODE MENUS");

const char *const kTabNames[kTabCount] = {N_("BUY"), N_("SETTINGS")};

std::mutex g_lock;
std::vector<std::string> g_header;      /* (under g_lock) */
std::vector<std::string> g_tabs[kTabCount];     /* (under g_lock) */
std::atomic<long long> g_beat{0};       /* Clock's ticks of the last beat(); 0: none */
std::atomic<bool> g_open{false};
std::atomic<bool> g_held{false};        /* opened by its key: it takes the keys */
std::atomic<int> g_scroll{0};           /* the first line of the tab's list shown */
std::atomic<int> g_page{1};             /* the list's lines last shown at once */
std::atomic<int> g_tab{kTabBuy};
std::atomic<bool> g_filterEvent{true};
std::atomic<bool> g_filterValue{true};
std::atomic<bool> g_confirm{false};     /* the SETTINGS tab asks "APPLY ...?" */
std::once_flag g_debugRead;
int g_logged = -1;                      /* the state last logged: 0 unavailable, 1 drawn (the render thread) */

bool logging()
{
    return settings::debug_tuning_advisor_log();
}

/* Whether a GT mode menu frame came in the last `age'. */
bool beat_within(Clock::duration age)
{
    const long long last = g_beat.load();
    return last != 0 && Clock::now().time_since_epoch().count() - last < age.count();
}

void close_panel(const char *why)
{
    const bool was = g_open.exchange(false);
    g_held = false;
    g_confirm = false;
    if (was && logging())
        pclog::write("PC: tuning panel: closed (%s)", why);
}

/* The BUY tab's optional filters, from [Game] TuningAdvisorFilters. */
void set_filter_bits(unsigned bits)
{
    settings::set_tuning_advisor_filters(bits);
    g_filterEvent = (bits & settings::kTuningFilterEvent) != 0;
    g_filterValue = (bits & settings::kTuningFilterValue) != 0;
    if (logging())
        pclog::write("PC: tuning panel: filters event=%s value=%s", g_filterEvent.load() ? "on" : "off",
                     g_filterValue.load() ? "on" : "off");
}

/* The SETTINGS tab's apply (1) or undo (2) sent to the game's thread, or
 * turned down at once without a GT mode menu frame. */
void request(int what)
{
    const char *name = what == 1 ? "apply" : "undo";
    if (!beat_within(std::chrono::duration_cast<Clock::duration>(kLive))) {
        pclog::write("PC: tuning: refused %s (no GT mode menu frame for 250 ms)", name);
        settings_menu::notice(tr(what == 1 ? N_("SETUP NOT APPLIED - ONLY IN THE GT MODE MENUS")
                                           : N_("CANNOT UNDO - ONLY IN THE GT MODE MENUS")),
                              3.0);
        return;
    }
    pclog::write("PC: tuning panel: %s sent", name);
    pc_tuning_advisor_request(what);
}

void log_state(int state)
{
    if (state == g_logged)
        return;
    g_logged = state;
    if (settings::debug_tuning_advisor_log())
        pclog::write(state != 0 ? "PC: tuning panel: drawn (a GT mode menu frame in the last 250 ms)"
                                : "PC: tuning panel: unavailable (no GT mode menu frame for 250 ms)");
}

/* The notice in place of the panel, at the top right. */
void notice(ID3D11RenderTargetView *bb)
{
    using overlay::rgba;
    int bw, bh;
    overlay::size(&bw, &bh);
    const char *text = tr(kUnavailable);
    const int s = std::max(1, (bh * 2 + 540) / 1080), unit = std::max(1, bh / 540);
    const float pad = 6.0f * unit;
    const float w = overlay::text_width(text, s) + 2.0f * pad + 2.0f * unit, h = 7.0f * s + 2.0f * pad;
    const float x = (float)bw - w - 8.0f * unit, y = 8.0f * unit;
    overlay::rect(x, y, w, h, rgba(0, 0, 0, 190));
    overlay::rect(x, y, 2.0f * unit, h, rgba(255, 200, 80, 255));
    overlay::text(x + pad + 2.0f * unit, y + pad, s, text, rgba(255, 200, 80, 255));
    overlay::end(bb);
}

} // namespace

void beat()
{
    /* [Debug] TuningAdvisorShow=on: the panel open from the first GT mode
     * menu frame (read once) */
    std::call_once(g_debugRead, [] {
        char v[16];
        GetPrivateProfileStringA("Debug", "TuningAdvisorShow", "off", v, sizeof(v), paths::ini_path().c_str());
        if (_stricmp(v, "on") == 0 || strcmp(v, "1") == 0) {
            g_open = true;
            pclog::write("settings: the tuning advisor's panel shown from the first GT mode menu frame "
                         "(TuningAdvisorShow)");
        }
    });
    g_beat = Clock::now().time_since_epoch().count();
}

void publish(const std::vector<std::string> &header, const std::vector<std::string> &buy,
             const std::vector<std::string> &settings)
{
    std::lock_guard<std::mutex> hold(g_lock);
    g_header = header;
    g_tabs[kTabBuy] = buy;
    g_tabs[kTabSettings] = settings;
}

void set_filters(bool event, bool value)
{
    g_filterEvent = event;
    g_filterValue = value;
}

void set_open(bool open)
{
    if (open)
        g_open = true;
    else
        close_panel("another menu");
}

void hotkey()
{
    if (g_held.load()) {
        close_panel("its key");
        return;
    }
    if (!settings::tuning_advisor()) {
        settings_menu::notice(tr("TUNING ADVISOR IS OFF (SETTINGS MENU, GAME)"), 2.0);
        if (logging())
            pclog::write("PC: tuning panel: key refused (the option is off)");
        return;
    }
    if (!beat_within(std::chrono::duration_cast<Clock::duration>(kLive))) {
        settings_menu::notice(tr(kUnavailable), 2.0);
        if (logging())
            pclog::write("PC: tuning panel: key refused (no GT mode menu frame for 250 ms)");
        return;
    }
    g_scroll = 0;
    g_open = true;
    g_held = true;
    if (logging())
        pclog::write("PC: tuning panel: opened by its key");
}

bool holds_input()
{
    return g_held.load(std::memory_order_relaxed);
}

void key(int vk, bool repeat)
{
    const int page = std::max(1, g_page.load());
    if (g_confirm.load()) {
        /* "APPLY ...? ENTER YES / ESC NO": the other keys wait */
        if (repeat)
            return;
        if (vk == VK_RETURN) {
            g_confirm = false;
            request(1);
        } else if (vk == VK_ESCAPE || vk == VK_BACK) {
            g_confirm = false;
            pclog::write("PC: tuning panel: apply cancelled");
        }
        return;
    }
    switch (vk) {
    case VK_ESCAPE:
    case VK_BACK:
        if (!repeat)
            close_panel(vk == VK_ESCAPE ? "Esc" : "Backspace");
        break;
    case VK_TAB:
    case VK_LEFT:
    case VK_RIGHT:
        if (repeat)
            break;
        if (vk != VK_TAB && g_tab.load() == kTabSettings) {
            /* the SETTINGS tab's Left and Right: its PROFILE line (AUTO,
             * each course, GENERAL, DIRT; the game's thread steps it),
             * shown from the top.  Tab changes the tab there. */
            pc_tuning_advisor_request(vk == VK_RIGHT ? 3 : 4);
            g_scroll = 0;
            if (logging())
                pclog::write("PC: tuning panel: profile %s", vk == VK_RIGHT ? "next" : "previous");
        } else {
            const int step = vk == VK_LEFT ? kTabCount - 1 : 1;
            g_tab = (g_tab.load() + step) % kTabCount;
            g_scroll = 0;
        }
        break;
    case VK_UP:
    case VK_DOWN:
    case VK_PRIOR:
    case VK_NEXT: {
        const int step = vk == VK_UP ? -1 : vk == VK_DOWN ? 1 : vk == VK_PRIOR ? -page : page;
        g_scroll = std::max(0, g_scroll.load() + step);     /* (the end: present's) */
        break;
    }
    case '1':
    case '2':
    case VK_NUMPAD1:
    case VK_NUMPAD2:
    case VK_SPACE:
        if (!repeat && g_tab.load() == kTabBuy) {
            static const unsigned kSteps[4] = {
                settings::kTuningFilterEvent | settings::kTuningFilterValue, settings::kTuningFilterEvent,
                settings::kTuningFilterValue, 0u};
            unsigned bits = settings::tuning_advisor_filters();
            if (vk == VK_SPACE) {
                int i = 0;
                while (i < 4 && kSteps[i] != bits)
                    i++;
                bits = kSteps[(i + 1) % 4];
            } else {
                bits ^= vk == '1' || vk == VK_NUMPAD1 ? settings::kTuningFilterEvent : settings::kTuningFilterValue;
            }
            set_filter_bits(bits);
        }
        break;
    case 'A':
    case VK_RETURN:
        if (!repeat && g_tab.load() == kTabSettings) {
            g_confirm = true;
            pclog::write("PC: tuning panel: apply asked (Enter yes, Esc no)");
        }
        break;
    case 'U':
        if (!repeat && g_tab.load() == kTabSettings)
            request(2);
        break;
    default:
        break;                          /* taken: the menu below does not move */
    }
}

bool open()
{
    return g_open.load(std::memory_order_relaxed);
}

void set_tab(int tab)
{
    if (tab >= 0 && tab < kTabCount)
        g_tab = tab;
}

int tab()
{
    return g_tab.load(std::memory_order_relaxed);
}

void present(ID3D11RenderTargetView *bb)
{
    using overlay::rgba;
    if (bb == nullptr || !g_open.load())
        return;
    const bool alive = beat_within(std::chrono::duration_cast<Clock::duration>(kLive));
    if (g_held.load() && !beat_within(std::chrono::duration_cast<Clock::duration>(kGone))) {
        close_panel("no GT mode menu frame for 2 s");
        return;
    }
    log_state(alive ? 1 : 0);
    if (!overlay::begin())
        return;
    if (!alive) {
        notice(bb);
        return;
    }

    const int tab = g_tab.load();
    std::vector<std::string> header, lines;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        header = g_header;
        lines = g_tabs[tab];
    }
    int bw, bh;
    overlay::size(&bw, &bh);
    const int unit = std::max(1, bh / 540), s = std::max(1, (bh * 2 + 540) / 1080);
    const float pad = 8.0f * unit, gap = 3.0f * s, pitch = 7.0f * s + gap, section = 2.0f * gap;
    const uint32_t amber = rgba(255, 200, 80, 255), text = rgba(230, 230, 230, 255),
                   dim = rgba(150, 150, 150, 255), cyan = rgba(90, 200, 255, 255);

    const std::string title = tr("TUNING ADVISOR");
    const std::string filters = trf("[%s] BALANCE  [%s] EVENT  [%s] VALUE FOR MONEY", "X",
                                    g_filterEvent.load() ? "X" : " ", g_filterValue.load() ? "X" : " ");
    const float tabGap = 4.0f * s;
    float tabsW = 0.0f;
    for (int t = 0; t < kTabCount; t++)
        tabsW += overlay::text_width(tr(kTabNames[t]), s) + 2.0f * tabGap + (t > 0 ? tabGap : 0.0f);

    /* the panel's width: its widest line, within the picture */
    float textW = std::max(overlay::text_width(title.c_str(), s), tabsW);
    for (const std::string &l : header)
        textW = std::max(textW, overlay::text_width(l.c_str(), s));
    if (tab == kTabBuy)
        textW = std::max(textW, overlay::text_width(filters.c_str(), s));
    for (const std::string &l : lines)
        textW = std::max(textW, overlay::text_width(l.c_str(), s));
    /* the SETTINGS tab's last line: its keys, or the apply's question */
    const bool asking = tab == kTabSettings && g_confirm.load();
    const std::string foot = tab != kTabSettings ? std::string()
                             : asking ? std::string(tr("APPLY THE SUGGESTED SETUP? ENTER YES / ESC NO"))
                                      : std::string(tr("LEFT/RIGHT: PROFILE   A OR ENTER: APPLY   U: UNDO   TAB: BUY"));
    if (!foot.empty())
        textW = std::max(textW, overlay::text_width(foot.c_str(), s));
    const float maxW = (float)bw - 16.0f * unit;
    const float w = std::min(textW + 2.0f * pad + 2.0f * unit, maxW);

    /* the lines that fit in the picture's height; the rest counted */
    const float top = 8.0f * unit, bottom = (float)bh - 8.0f * unit;
    const float fixedH = 2.0f * pad + pitch * (1 + (float)header.size()) + section + (pitch + gap) + section +
                        (tab == kTabBuy ? pitch + section : 0.0f) + (foot.empty() ? 0.0f : section + pitch);
    int room = (int)((bottom - top - fixedH) / pitch);
    room = std::max(room, 1);
    /* scrolled (Up / Down): from line `first', the lines above and below
     * counted on a line of their own */
    const int total = (int)lines.size();
    int first = std::min(g_scroll.load(), std::max(0, total - std::max(1, room - 1)));
    first = std::max(first, 0);
    g_scroll = first;
    std::vector<std::string> shown;
    if (first > 0)
        shown.push_back(trf("... %d ABOVE", first));
    int at = first;
    while (at < total && (int)shown.size() < room - (total - at > room - (int)shown.size() ? 1 : 0))
        shown.push_back(lines[at++]);
    if (at < total)
        shown.push_back(trf("... %d MORE", total - at));
    g_page = std::max(1, at - first);
    /* the log: the list's window as it changes (the render thread) */
    static int s_logTab = -1, s_logFirst = -1, s_logAt = -1, s_logTotal = -1;
    if (logging() && (tab != s_logTab || first != s_logFirst || at != s_logAt || total != s_logTotal)) {
        s_logTab = tab;
        s_logFirst = first;
        s_logAt = at;
        s_logTotal = total;
        pclog::write("PC: tuning panel: list %s lines %d to %d of %d%s%s", tab == kTabBuy ? "buy" : "settings",
                     total > 0 ? first + 1 : 0, at, total, first == 0 ? " top" : "", at >= total ? " end" : "");
    }
    const float h = fixedH + pitch * (float)(shown.empty() ? 1 : shown.size());
    const float x = ((float)bw - w) * 0.5f, y = top;

    overlay::rect(x, y, w, h, rgba(0, 0, 0, 200));
    overlay::rect(x, y, 2.0f * unit, h, amber);
    const float tx = x + pad + 2.0f * unit;
    float ty = y + pad;
    overlay::text(tx, ty, s, title.c_str(), amber);
    ty += pitch;
    for (const std::string &l : header) {
        overlay::text(tx, ty, s, l.c_str(), text);
        ty += pitch;
    }
    ty += section;
    /* the tabs: the one shown on amber */
    float cx = tx;
    for (int t = 0; t < kTabCount; t++) {
        const char *name = tr(kTabNames[t]);
        const float tw = overlay::text_width(name, s) + 2.0f * tabGap;
        if (t == tab)
            overlay::rect(cx, ty - gap, tw, 7.0f * s + 2.0f * gap, amber);
        else
            overlay::rect(cx, ty - gap, tw, 7.0f * s + 2.0f * gap, rgba(60, 60, 60, 255));
        overlay::text(cx + tabGap, ty, s, name, t == tab ? rgba(0, 0, 0, 255) : dim);
        cx += tw + tabGap;
    }
    ty += pitch + gap + section;
    if (tab == kTabBuy) {
        overlay::text(tx, ty, s, filters.c_str(), cyan);
        ty += pitch + section;
    }
    if (shown.empty())
        overlay::text(tx, ty, s, tr("NOTHING TO SHOW"), dim);
    for (const std::string &l : shown) {
        overlay::text(tx, ty, s, l.c_str(), text);
        ty += pitch;
    }
    if (shown.empty())
        ty += pitch;
    if (!foot.empty())
        overlay::text(tx, ty + section, s, foot.c_str(), asking ? amber : dim);
    overlay::end(bb);
}

} // namespace tuning_osd
