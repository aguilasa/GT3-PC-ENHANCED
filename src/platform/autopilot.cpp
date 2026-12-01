/* autopilot.cpp - the autopilot's switch (autopilot.h). */
#include "platform/autopilot.h"
#include "platform/log.h"
#include "platform/overlay.h"
#include "platform/ui_text.h"

#include <algorithm>
#include <atomic>
#include <chrono>

namespace autopilot {
namespace {

std::atomic<bool> g_inRace{false};
std::atomic<bool> g_wanted{false};

using Clock = std::chrono::steady_clock;

/* A race frame this recent: the race runs (a paused one, or none, leaves it
 * older). */
constexpr auto kLive = std::chrono::milliseconds(250);
std::atomic<long long> g_viewFrame{0};          /* Clock's ticks of the last view(); 0: none */
std::atomic<bool> g_viewDriven{false};          /* its value */

} // namespace

void race(bool on)
{
    g_inRace = on;
}

bool in_race()
{
    return g_inRace.load(std::memory_order_relaxed);
}

void set_wanted(bool on)
{
    if (g_wanted.exchange(on) != on)
        pclog::write("PC: autopilot: request %s", on ? "set" : "cleared");
}

bool wanted()
{
    return g_wanted.load(std::memory_order_relaxed);
}

void key()
{
    if (!g_inRace.load())
        return;
    set_wanted(!g_wanted.load());
}

void view(bool driven)
{
    g_viewDriven = driven;
    g_viewFrame = Clock::now().time_since_epoch().count();
}

void present(ID3D11RenderTargetView *bb)
{
    using overlay::rgba;
    const long long last = g_viewFrame.load();
    if (bb == nullptr || last == 0 || !g_viewDriven.load() ||
        Clock::now().time_since_epoch().count() - last >=
            std::chrono::duration_cast<Clock::duration>(kLive).count() ||
        !overlay::begin())
        return;
    int bw, bh;
    overlay::size(&bw, &bh);
    const char *label = tr("AUTOPILOT");             /* the F2 menu's GAME > AUTOPILOT */
    const int s = std::max(1, bh / 540);
    const float pad = 6.0f * s;
    const float w = overlay::text_width(label, s) + 2.0f * pad + 2.0f * s;
    const float h = 12.0f * s + 2.0f * pad - 3.0f * s;
    const float x = (float)bw - w - 8.0f * s, y = 8.0f * s;
    overlay::rect(x, y, w, h, rgba(0, 0, 0, 190));
    overlay::rect(x, y, 2.0f * s, h, rgba(90, 200, 255, 255));
    overlay::text(x + pad + 2.0f * s, y + pad, s, label, rgba(90, 200, 255, 255));
    overlay::end(bb);
}

} // namespace autopilot
