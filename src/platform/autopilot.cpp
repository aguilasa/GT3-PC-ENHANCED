/* autopilot.cpp - the autopilot's switch (autopilot.h). */
#include "platform/autopilot.h"
#include "platform/log.h"

#include <atomic>

namespace autopilot {
namespace {

std::atomic<bool> g_inRace{false};
std::atomic<bool> g_wanted{false};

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

} // namespace autopilot
