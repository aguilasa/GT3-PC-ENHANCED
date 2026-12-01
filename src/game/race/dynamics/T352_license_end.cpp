/* T352 (0x001EF520..0x001EF8B8): the end of a license test.  Events posted to
 * the race event queue: 9 failed, 5 finished (car index, delay 2).
 *
 * Retail T352's .rodata (0x0033CC98..0x0033CCB9; nothing references it:
 * DATA_START): "bad_alloc", t9UnitArena1Ui64. */
#include <new>                              /* (unused: "bad_alloc") */
#define GAME_T153_EMITS_TYPEINFO            /* UnitArena<64>'s type name */
#include "game/race/core/T153_race_course.h"          /* (seen: UnitArena<64>) */
#include "game/race/dynamics/dynamics_conductor_internal.h"
#include "game/race/dynamics/T305_dynamics_conductor.h"
#ifndef _WIN32
#include "game/app/pc_autopilot.h"                     /* pc_autopilot_used */
#include "game/data/T484_race_database.h"              /* RaceDataBase (getGoldTime ...) */
#include "game/data/T489_car_database.h"               /* db_race_name */
#include "platform/log.h"

static void pc_license_log(RaceOrganization *o, DynCarState *st, int rank, int time, const char *fault);
#endif
// DATA_START 0x0033CC98

// FUNC 0x001EF520 DynamicsConductor::licenseFailed
/* reason (3: course out, 4: collision) is not read (PC: the log's). */
void DynamicsConductor::licenseFailed(RaceCarState *car, int reason)
{
    RaceOrganization *o = org;
    DynCarState *st = &car->st;

    if (o->backgroundMode != 0)
        return;
    car_finish(car, 2);
    if (st->noController != 0)
        return;
    if (o->demonstration != 0)
        return;
    o->eventQueue.post(RACE_EVENT_LICENSE_FAILED, st->carIndex, 0);
    if (mode == 0) {
        o->result.rank = -1;
        o->result.time = RACE_TIME_INVALID;
#ifndef _WIN32
        pc_license_log(o, st, -1, -1, reason == 3 ? "course-out" : reason == 4 ? "collision" : "other");
#endif
    }
}

// FUNC 0x001EF5C0 DynamicsConductor::licenseFinished
/* The car's run ends with time: the rank is i + 1 for the first i of the
 * getTargetCount() (5) targets whose time getTargetTime(i) the time does not
 * exceed.  getTargetTime gives the record's gold / silver / bronze for i 1..3
 * and 0 for i 0 and 4, so the ranks are 2..4 (1 only for a time of 0); none
 * fails the test (event 9).  Outside a replay (mode 0) the result gets the
 * rank and the time and the lap record is checked.
 * Callers: licenseCheckStop, DynamicsConductorLicense::virtual_17 /
 * virtual_18. */
void DynamicsConductor::licenseFinished(RaceCarState *car, u32 time)
{
    DynCarState *st = &car->st;
    RaceOrganization *o = org;
    int found = 0;
    int finishMode = 3;
    int rank, count, i;

    /* Cases 0, 3 and 4 apart (retail's case tree: == 1, == 0, then 3..4);
     * every type but 1 keeps 3.  98.2%: retail tests 3..4 with slti, the
     * u32 index (needed for the == 0 leaf) gives sltiu; an int index gives
     * an extra range test. */
    switch ((u32)getRules()->licenseType) {
    case 1:                                 /* the stop-in-the-box test */
        finishMode = 1;
        break;
    case 0:
    case 3:
    case 4:
        finishMode = 3;
        break;
    }
    car_finish(car, finishMode);
    if (st->noController == 0) {
        if (o->backgroundMode != 0)
            return;
        if (o->demonstration != 0) {
            o->eventQueue.post(RACE_EVENT_GOAL, st->carIndex, 2);
        } else {
            rank = 0;
            count = o->getTargetCount();
            for (i = 0; i < count; i++) {
                if (!((u32)o->getTargetTime(i) < time)) {
                    rank = i + 1;
                    found = 1;
                    break;
                }
            }
            if (found) {
                if (mode != 0)
                    o->eventQueue.post(RACE_EVENT_GOAL, st->carIndex, 2);
            } else {
                o->eventQueue.post(RACE_EVENT_LICENSE_FAILED, st->carIndex, 0);
            }
            if (mode == 0) {
                o->result.rank = rank;
                o->result.time = time;
                checkLapRecord(st->carIndex, time);
#ifndef _WIN32
                pc_license_log(o, st, rank, (int)time, found ? "none" : "slow");
#endif
            }
        }
    }
    dc_post_lap_time(this, st->carIndex, 1, time, time, car->st.fault);
}

// FUNC 0x001EF780 DynamicsConductor::licenseCheckStop
/* License slot 13: a course out (fault bit 1) or a collision (bit 0) fails
 * the test; in a stop test (rules.licenseType 1) a stop in the box ends it,
 * the time interpolated by the speed left (km/h, 0..1) as a frame fraction. */
void DynamicsConductor::licenseCheckStop(RaceCarState *car)
{
    DynCarState *st = &car->st;
    f32 speed;
    u32 time;

    if (st->finished != 0)
        return;
    if (pcFaultsBeforeControl(car) != 0)
        return;                             /* PC: no fault before the player has the car */
    if (st->fault & 2) {
        licenseFailed(car, 3);
        return;
    }
    if (st->fault & 1) {
        licenseFailed(car, 4);
        return;
    }
    if (getRules()->licenseType != 1)
        return;
    if (car_stopped_in_box(car, &speed) == 0)
        return;
    time = (clock + (int)(speed * 50.0f)) / 3 - st->lapStartTime;
    if (org->loggerMode != 0) {
        int sector = virtual_7(car, 1);

        car_sector_end(car, sector, time, org->loggerCreating);
    }
    licenseFinished(car, time);
}

/* PC (no original): T305_dynamics_conductor.h.  The computer's cars (a
 * demonstration's too) as the original. */
int DynamicsConductor::pcFaultsBeforeControl(RaceCarState *car)
{
    DynCarState *st = &car->st;
    RaceOrganization *o = org;

    if (st->driver != DRIVER_PAD)
        return 0;
    if (st->ctrlMode == CTRL_DRIVER && o->startFlag == 0 && o->countDown == 0)
        return 0;
#ifndef _WIN32
    /* The autopilot drives the player's car (CTRL_COMPUTER, the car still
     * DRIVER_PAD): its course outs and collisions are the player's. */
    if (st->ctrlMode == CTRL_COMPUTER && st->finished == 0 && pc_autopilot_used(st->carIndex) &&
        o->startFlag == 0 && o->countDown == 0)
        return 0;
#endif
    DynCar_clearFaults(car);
    return 1;
}

#ifndef _WIN32
/* A live test's end in the log, for measuring the tests (the autopilot's
 * among them): "PC: autopilot: license <race> rank <n> time <ms> fault
 * <none|slow|course-out|collision> driver <d> autopilot <0|1> gold <ms>
 * silver <ms> bronze <ms>"; rank 2..4 gold..bronze, 0 slower than bronze,
 * -1 a fault (time -1). */
static void pc_license_log(RaceOrganization *o, DynCarState *st, int rank, int time, const char *fault)
{
    RaceDataBase *db = o->raceDB;

    pclog::write("PC: autopilot: license %s rank %d time %d fault %s driver %d autopilot %d gold %d silver %d "
                 "bronze %d",
                 db_race_name((s64)o->raceCode), rank, time, fault, (int)st->driver,
                 pc_autopilot_used(st->carIndex) ? 1 : 0, db->getGoldTime(), db->getSilverTime(),
                 db->getBronzeTime());
}
#endif /* !_WIN32 */
