/* tuning_osd.cpp - the tuning advisor's panel (tuning_osd.h).  No original:
 * new PC code, Linux only. */
#include "platform/tuning_osd.h"
#include "platform/log.h"
#include "platform/overlay.h"
#include "platform/paths.h"
#include "platform/settings.h"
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

const char *const kTabNames[kTabCount] = {N_("BUY"), N_("SETTINGS")};

std::mutex g_lock;
std::vector<std::string> g_header;      /* (under g_lock) */
std::vector<std::string> g_tabs[kTabCount];     /* (under g_lock) */
std::atomic<long long> g_beat{0};       /* Clock's ticks of the last beat(); 0: none */
std::atomic<bool> g_open{false};
std::atomic<int> g_tab{kTabBuy};
std::atomic<bool> g_filterEvent{true};
std::atomic<bool> g_filterValue{true};
std::once_flag g_debugRead;
int g_logged = -1;                      /* the state last logged: 0 unavailable, 1 drawn (the render thread) */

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
    const char *text = tr("TUNING ADVISOR UNAVAILABLE - ONLY IN THE GT MODE MENUS");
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
    g_open = open;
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
    const long long last = g_beat.load();
    const bool alive = last != 0 && Clock::now().time_since_epoch().count() - last <
                                        std::chrono::duration_cast<Clock::duration>(kLive).count();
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
    const float maxW = (float)bw - 16.0f * unit;
    const float w = std::min(textW + 2.0f * pad + 2.0f * unit, maxW);

    /* the lines that fit in the picture's height; the rest counted */
    const float top = 8.0f * unit, bottom = (float)bh - 8.0f * unit;
    const float fixedH = 2.0f * pad + pitch * (1 + (float)header.size()) + section + (pitch + gap) + section +
                        (tab == kTabBuy ? pitch + section : 0.0f);
    int room = (int)((bottom - top - fixedH) / pitch);
    room = std::max(room, 1);
    std::vector<std::string> shown = lines;
    if ((int)shown.size() > room) {
        const int more = (int)lines.size() - (room - 1);
        shown.resize(room - 1);
        shown.push_back(trf("... %d MORE", more));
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
    overlay::end(bb);
}

} // namespace tuning_osd
