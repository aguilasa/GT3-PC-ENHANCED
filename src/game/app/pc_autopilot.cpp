/* pc_autopilot.cpp - the autopilot (pc_autopilot.h).  No original: new PC
 * code, Linux only. */
#ifndef _WIN32
#include "game/app/pc_autopilot.h"
#include "game/app/pc_autopilot_license.h"        /* the licence tests' context, profile and guard */
#include "game/car/physics/T302_car_state.h"            /* RaceCarState, DynCarState, car_is_held */
#include "game/car/physics/T341_gear_mode.h"            /* car_mode_computer, car_mode_driver */
#include "game/car/physics/T342_car_input.h"            /* CarInput, CAR_INPUT_AUTOPILOT */
#include "game/race/core/T121_race_entry.h"             /* RaceEntryCar (state) */
#include "game/race/core/T125_race_organization.h"      /* RaceOrganization::getRace */
#include "game/race/core/T129_race_base.h"              /* RaceBase (camera, replayMode), CameraManager */
#include "game/race/core/T413_race_input.h"             /* RaceInput (replayMode, port) */
#include "game/race/dynamics/T305_dynamics_conductor.h" /* DynamicsConductor::getCountDown */
#include "game/race/race_cars.h"                        /* PC_RACE_CARS_MAX */
#include "platform/autopilot.h"
#include "platform/log.h"
#include "platform/settings.h"

#include <stdlib.h>

#include <mutex>
#include <vector>

namespace {

constexpr int kFramesPerSecond = 60;

/* per car, cleared by pc_autopilot_reset */
struct ApCar {
    bool latch;                                 /* the autopilot took the car (and has not given it back) */
    bool used;                                  /* it drove the car in this run */
    bool refusedLogged;                         /* a refused take logged */
    bool waitLogged;                            /* a request waiting for the car logged */
    int  frame;                                 /* the car's frames since its start */
    int  seenCtrl;                              /* ctrlMode at the last frame's start (-1: none yet) */
};
ApCar g_cars[PC_RACE_CARS_MAX];

/* the toggle switch's schedule: the frames at which the request turns over */
std::once_flag g_toggleOnce;
std::vector<int> g_toggleFrames;
int g_liveFrame;                                /* player 1's live frames since the race's start */

bool replay_sync_on()
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("GT3PC_REPLAY_SYNC");
        on = (e != NULL ? atoi(e) > 0 : settings::debug_replay_sync()) ? 1 : 0;
    }
    return on != 0;
}

void parse_toggle()
{
    const char *s = settings::debug_autopilot_toggle();
    while (s != NULL && *s != '\0') {
        char *end;
        const double secs = strtod(s, &end);
        if (end == s) {
            s++;                                /* a separator (or anything else) skipped */
            continue;
        }
        if (secs >= 0.0)
            g_toggleFrames.push_back((int)(secs * kFramesPerSecond + 0.5));
        s = end;
    }
}

/* RaceInput::read's live modes (0, and 3: as 0) */
bool live(const RaceInput *ri)
{
    return ri->replayMode == 0 || ri->replayMode == 3;
}

const char *prefix(const RaceCarState *car)
{
    return live(car->input) ? "PC: autopilot" : "PC: autopilot (replay)";
}

void log_ctrl(RaceCarState *car, ApCar *a)
{
    const int mode = car->st.ctrlMode;

    if (mode == a->seenCtrl)
        return;
    a->seenCtrl = mode;
    if (replay_sync_on())
        pclog::write("%s: control: car %d frame %d mode %d", prefix(car), (int)car->st.carIndex, a->frame, mode);
}

/* The badge (platform/autopilot.h): whether the autopilot drives the car of
 * the race's current view (its latch; the replayed one in a replay), none
 * in an attract demo. */
void publish_view(RaceCarState *car)
{
    RaceBase *race = car->org != NULL ? car->org->getRace() : NULL;
    bool driven = false;

    if (race != NULL && race->replayMode != RACE_DEMO) {
        CameraManager *cm = &race->camera;
        const int views = (int)(sizeof(cm->views) / sizeof(cm->views[0]));
        RaceEntryCar *entry = cm->current >= 0 && cm->current < views ? cm->views[cm->current].targetInfo.car[0] : NULL;
        const int i = entry != NULL && entry->state != NULL ? (int)entry->state->st.carIndex : -1;
        driven = i >= 0 && i < PC_RACE_CARS_MAX && g_cars[i].latch;
    }
    autopilot::view(driven);
}

}  // namespace

void pc_autopilot_input(RaceInput *ri, CarInput *in)
{
    if (ri->port != 0)
        return;                                 /* player 1 only */
    std::call_once(g_toggleOnce, parse_toggle);
    if (!g_toggleFrames.empty()) {
        bool on = false;
        for (int f : g_toggleFrames)
            if (f <= g_liveFrame)
                on = !on;
        autopilot::set_wanted(on);
    }
    g_liveFrame++;
    if (autopilot::wanted())
        in->flags |= CAR_INPUT_AUTOPILOT;
    else
        in->flags &= (u8)~CAR_INPUT_AUTOPILOT;
}

void pc_autopilot_update(RaceCarState *car, const CarInput *in)
{
    DynCarState *st = &car->st;
    if (st->carIndex >= PC_RACE_CARS_MAX)
        return;
    ApCar *a = &g_cars[st->carIndex];
    const bool want = (in->flags & CAR_INPUT_AUTOPILOT) != 0;

    log_ctrl(car, a);
    if (want && st->ctrlMode == CTRL_DRIVER && st->pitTimer == 0 && st->finished == 0 && !car_is_held(car)) {
        if (car_mode_computer(car) != 0) {
            a->latch = true;
            a->used = true;
            a->refusedLogged = false;
            a->waitLogged = false;
            pclog::write("%s: on: car %d frame %d (%.2f s)", prefix(car), (int)st->carIndex, a->frame,
                         (double)a->frame / kFramesPerSecond);
            pc_autopilot_license_take(car);
        } else if (!a->refusedLogged) {
            a->refusedLogged = true;
            pclog::write("%s: take refused (no racing line): car %d frame %d, tried again each frame", prefix(car),
                         (int)st->carIndex, a->frame);
        }
    } else if (!want && a->latch && st->ctrlMode == CTRL_COMPUTER && st->finished == 0) {
        if (car_mode_driver(car) != 0) {
            a->latch = false;
            pc_autopilot_license_give_back(car);
            pclog::write("%s: off: car %d frame %d (%.2f s)", prefix(car), (int)st->carIndex, a->frame,
                         (double)a->frame / kFramesPerSecond);
        }
    } else if (!want && a->latch && st->ctrlMode == CTRL_DRIVER) {
        a->latch = false;                       /* the game gave it back meanwhile (the pit's exit) */
        pc_autopilot_license_give_back(car);
    } else if (want && !a->latch && st->finished == 0 && !a->waitLogged) {
        a->waitLogged = true;                   /* before the start: the countdown, a rolling start's run-up */
        pclog::write("%s: request waits for the car: car %d frame %d (control %d, pit %d, countdown %d)",
                     prefix(car), (int)st->carIndex, a->frame, (int)st->ctrlMode, (int)st->pitTimer,
                     car->dc->getCountDown());
    }
    log_ctrl(car, a);
    a->frame++;
    publish_view(car);
}

void pc_autopilot_reset(RaceCarState *car)
{
    const int i = car->st.carIndex;

    if (i < PC_RACE_CARS_MAX) {
        g_cars[i] = ApCar();
        g_cars[i].seenCtrl = -1;
    }
    pc_autopilot_license_reset(car);
    g_liveFrame = 0;                            /* every car starts together: the race's start */
}

bool pc_autopilot_used(int carIndex)
{
    return carIndex >= 0 && carIndex < PC_RACE_CARS_MAX && g_cars[carIndex].used;
}

#endif /* !_WIN32 */
