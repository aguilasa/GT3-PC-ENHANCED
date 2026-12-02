/* pc_autopilot_license.cpp - the autopilot in a licence test
 * (pc_autopilot_license.h).  No original: new PC code, Linux only. */
#ifndef _WIN32
#include "game/app/pc_autopilot_license.h"
#include "game/car/physics/T302_car_state.h"            /* RaceCarState, DynCarState, AIDriver */
#include "game/car/physics/T347_ground_surface.h"       /* ground_is_off_course */
#include "game/course/T179_course_data.h"               /* CourseData (runway, objs) */
#include "game/course/T457_runway.h"                    /* Runway (objectCount) */
#include "game/data/T489_car_database.h"                /* db_race_name, race_name_split */
#include "game/race/core/T125_race_organization.h"      /* RaceOrganization (raceCode, getTargetTime) */
#include "game/race/core/T153_race_course.h"            /* RaceCourse::getContact, RunwayContact */
#include "game/race/core/T413_race_input.h"             /* RaceInput (replayMode) */
#include "game/race/dynamics/T305_dynamics_conductor.h" /* DynamicsConductor (getRules, isDirtCourse) */
#include "game/race/dynamics/T326_race_rule_options.h"  /* RaceRuleOptions (licenseType, laps) */
#include "game/race/race_cars.h"                        /* PC_RACE_CARS_MAX */
#include "platform/log.h"

#include <math.h>

namespace {

constexpr float kMsToKmh = 3.6f;

/* The safe profile: the braking margin (AIParams.brakeScale at least this),
 * the lift and brake beyond the steering limit (slideThrottle, slideBrake
 * times this) and the steering speed (steerRate times this). */
constexpr float kSafeBrakeScale = 1.10f;
constexpr float kSafeSlide = 1.3f;
constexpr float kSafeSteerRate = 0.95f;

/* The guard: the times ahead (s) and how hard each one acts (0..1) when two
 * or more wheels come out there; the brake at the hardest; the steering
 * moved away from the side the wheels come out on (rad at the hardest, and
 * its speed, rad/s); the brake at most kSlideBrake while the car slides
 * (its body slip angle above kSlideAngle, rad); the throttle at most
 * kOffThrottle while two or more wheels are off the course. */
constexpr int   kAheadCount = 3;
constexpr float kAhead[kAheadCount] = { 0.4f, 0.8f, 1.2f };
constexpr float kAheadWeight[kAheadCount] = { 1.0f, 0.5f, 0.25f };
constexpr float kGuardBrake = 0.6f;
constexpr float kSteerNudge = 0.06f;
constexpr float kSteerNudgeRate = 0.5f;
constexpr float kSlideAngle = 0.25f;
constexpr float kSlideBrake = 0.3f;
constexpr float kOffThrottle = 0.2f;
constexpr int   kWheelsOut = 2;
/* the body's side beyond the wheels (m): probed for the road's edge (a wall) */
constexpr float kBodyMargin = 0.6f;

/* per car, cleared by pc_autopilot_license_reset */
struct LicCar {
    PcLicenseContext ctx;
    bool  driving;                              /* the autopilot drives (take .. give-back) */
    bool  profiled;                             /* the safe profile applied: the originals below kept */
    float brakeScale, slideThrottle, slideBrake, steerRate;
    bool  headingKnown;                         /* heading holds the last frame's */
    float heading;                              /* the velocity's heading, rad */
    float steerOffset;                          /* added to the computer's steering, rad */
    int   acted;                                /* the frames the guard acted on */
    float minSpeed;                             /* the lowest speed while acting, m/s */
    bool  logged;                               /* the guard's line written for this run */
};
LicCar g_cars[PC_RACE_CARS_MAX];

const char *prefix(const RaceCarState *car)
{
    const RaceInput *ri = car->input;
    const bool live = ri == NULL || ri->replayMode == 0 || ri->replayMode == 3;

    return live ? "PC: autopilot" : "PC: autopilot (replay)";
}

LicCar *lic(const RaceCarState *car)
{
    const int i = car->st.carIndex;

    return i < PC_RACE_CARS_MAX ? &g_cars[i] : NULL;
}

void read_context(RaceCarState *car, PcLicenseContext *c)
{
    RaceOrganization *org = car->org;
    DynamicsConductor *dc = car->dc;
    RaceRuleOptions *rules = dc->getRules();
    RaceCourse *course = car->course;
    CourseData *data = course != NULL ? course->data : NULL;
    Runway *runway = data != NULL ? data->runway : NULL;

    *c = PcLicenseContext();
    c->type = rules->licenseType;
    if (c->type == 0)
        return;
    c->known = true;
    c->race = db_race_name((s64)org->raceCode);
    race_name_split(c->race, &c->kind, &c->index);
    c->gold = org->getTargetTime(1);
    c->silver = org->getTargetTime(2);
    c->bronze = org->getTargetTime(3);
    c->dirt = dc->isDirtCourse() != 0;
    c->pylons = runway != NULL && data->objs != NULL ? (int)runway->objectCount : 0;   /* setupRigidBodies' */
    c->laps = rules->laps;
    c->length = runway != NULL ? runway->lapLength : 0.0f;
}

void log_guard(RaceCarState *car, LicCar *l)
{
    if (l->logged)
        return;
    l->logged = true;
    pclog::write("%s: guard %d %.1f (car %d: frames it acted on, its lowest km/h then)", prefix(car), l->acted,
                 l->acted > 0 ? (double)(l->minSpeed * kMsToKmh) : -1.0, (int)car->st.carIndex);
}

/* The road under (x, y) (world axes, z up) at height z: off the course
 * (an off-course surface, or no road when `road' is set).  *sector is the
 * hint, updated; a point the hint's neighbours do not hold is looked for
 * in every sector of its cell. */
bool point_out(RaceCourse *course, int *sector, float x, float y, float z, bool surface)
{
    RunwayContact c;

    c.x = x;
    c.y = z;
    c.z = -y;
    c.sector = *sector;
    course->getContact(&c);
    if (c.offRoad != 0 && *sector >= 0) {
        c.x = x;
        c.y = z;
        c.z = -y;
        c.sector = -1;
        course->getContact(&c);
    }
    if (c.offRoad != 0)
        return true;
    *sector = c.sector;
    return surface && ground_is_off_course(&c) != 0;
}

/* The wheels (bits 0..3: FL FR RL RR) off the course t s ahead along the
 * car's arc: its speed, its velocity's heading and that heading's turn rate
 * kept. */
int wheels_out(RaceCarState *car, float t, float speed, float heading, float turn, bool surface)
{
    const DynCarState *st = &car->st;
    const float a = turn * t;                    /* the heading's change */
    float dx, dy;                                /* the body's travel */

    if (fabsf(a) < 1e-4f) {
        dx = speed * cosf(heading) * t;
        dy = speed * sinf(heading) * t;
    } else {
        const float r = speed / turn;            /* the arc's radius (signed) */
        const float c = cosf(heading), s = sinf(heading);
        const float along = r * sinf(a), across = r * (1.0f - cosf(a));

        dx = along * c - across * s;
        dy = along * s + across * c;
    }
    const float ca = cosf(a), sa = sinf(a);
    /* the body's left (from the front right wheel to the front left one) */
    float lx = st->wheel[0].offX - st->wheel[1].offX, ly = st->wheel[0].offY - st->wheel[1].offY;
    const float ll = sqrtf(lx * lx + ly * ly);
    lx = ll > 0.1f ? lx / ll * kBodyMargin : 0.0f;
    ly = ll > 0.1f ? ly / ll * kBodyMargin : 0.0f;
    int out = 0;
    for (int i = 0; i < 4; i++) {
        const DynWheel *w = &st->wheel[i];
        const float side = (i & 1) == 0 ? 1.0f : -1.0f;  /* FL, RL on the left */
        int sector = car->contact[i].sector;
        const float ox = w->offX + side * lx, oy = w->offY + side * ly;
        const float x = st->pos[0] + dx + w->offX * ca - w->offY * sa;
        const float y = st->pos[1] + dy + w->offX * sa + w->offY * ca;
        const float z = st->pos[2] + w->offZ;

        if (point_out(car->course, &sector, x, y, z, surface)
            || point_out(car->course, &sector, st->pos[0] + dx + ox * ca - oy * sa,
                         st->pos[1] + dy + ox * sa + oy * ca, z, false))
            out |= 1 << i;
    }
    return out;
}

int bits(int m)
{
    return (m & 1) + (m >> 1 & 1) + (m >> 2 & 1) + (m >> 3 & 1);
}

float wrap_pi(float a)
{
    while (a > (float)M_PI)
        a -= 2.0f * (float)M_PI;
    while (a < -(float)M_PI)
        a += 2.0f * (float)M_PI;
    return a;
}

}  // namespace

const PcLicenseContext *pc_autopilot_license(int carIndex)
{
    if (carIndex < 0 || carIndex >= PC_RACE_CARS_MAX || !g_cars[carIndex].ctx.known)
        return NULL;
    return &g_cars[carIndex].ctx;
}

void pc_autopilot_license_take(RaceCarState *car)
{
    LicCar *l = lic(car);

    if (l == NULL)
        return;
    if (!l->ctx.known) {
        read_context(car, &l->ctx);
        if (!l->ctx.known)
            return;
        const PcLicenseContext *c = &l->ctx;
        pclog::write("%s: license mode %s type %d gold %d dirt %d pylons %d (kind %d index %d, silver %d bronze %d, "
                     "laps %d, lap %.1f m)",
                     prefix(car), c->race, c->type, c->gold, c->dirt ? 1 : 0, c->pylons, c->kind, c->index, c->silver,
                     c->bronze, c->laps, (double)c->length);
    }
    l->driving = true;
    l->headingKnown = false;
    l->acted = 0;
    l->minSpeed = 0.0f;
    l->steerOffset = 0.0f;
    l->logged = false;
    if (!l->ctx.dirt && !l->profiled) {
        AIParams *p = &car->ai.params;

        l->profiled = true;
        l->brakeScale = p->brakeScale;
        l->slideThrottle = p->slideThrottle;
        l->slideBrake = p->slideBrake;
        l->steerRate = p->steerRate;
        if (p->brakeScale < kSafeBrakeScale)
            p->brakeScale = kSafeBrakeScale;
        p->slideThrottle *= kSafeSlide;
        p->slideBrake *= kSafeSlide;
        p->steerRate *= kSafeSteerRate;
        pclog::write("%s: safe profile: car %d brakeScale %.3f -> %.3f, slideThrottle %.3f -> %.3f, slideBrake %.3f "
                     "-> %.3f, steerRate %.3f -> %.3f",
                     prefix(car), (int)car->st.carIndex, (double)l->brakeScale, (double)p->brakeScale,
                     (double)l->slideThrottle, (double)p->slideThrottle, (double)l->slideBrake,
                     (double)p->slideBrake, (double)l->steerRate, (double)p->steerRate);
    }
}

void pc_autopilot_license_give_back(RaceCarState *car)
{
    LicCar *l = lic(car);

    if (l == NULL || !l->ctx.known)
        return;
    if (l->driving)
        log_guard(car, l);
    l->driving = false;
    l->steerOffset = 0.0f;
    if (l->profiled) {
        AIParams *p = &car->ai.params;

        l->profiled = false;
        p->brakeScale = l->brakeScale;
        p->slideThrottle = l->slideThrottle;
        p->slideBrake = l->slideBrake;
        p->steerRate = l->steerRate;
    }
}

void pc_autopilot_license_reset(RaceCarState *car)
{
    LicCar *l = lic(car);

    if (l != NULL)
        *l = LicCar();
}

void pc_autopilot_license_guard(RaceCarState *car)
{
    LicCar *l = lic(car);
    DynCarState *st = &car->st;
    AIDriver *ai = &car->ai;

    if (l == NULL || !l->driving || !l->ctx.known || car->course == NULL)
        return;
    if (st->finished != 0) {
        l->steerOffset = 0.0f;
        log_guard(car, l);
        return;
    }

    const bool surface = !l->ctx.dirt;           /* the course-out rule's surfaces (none on dirt) */
    const float vx = st->vel[0];
    const float vy = st->vel[1];
    const float speed = sqrtf(vx * vx + vy * vy);
    const float heading = atan2f(vy, vx);
    const float slip = fabsf(st->speedX) > 1.0f ? atan2f(st->speedY, fabsf(st->speedX)) : 0.0f;
    float turn = 0.0f;                           /* the heading's turn rate, rad/s */

    if (l->headingKnown && car->dt > 0.0f)
        turn = wrap_pi(heading - l->heading) / car->dt;
    l->heading = heading;
    l->headingKnown = true;

    /* the wheels already off */
    int off = 0;
    if (surface) {
        for (int i = 0; i < 4; i++)
            if (car->contact[i].offRoad == 0 && ground_is_off_course(&car->contact[i]) != 0)
                off++;
    }

    /* the wheels carried ahead along the arc: the nearest time with two or
     * more out, and the side they are on (> 0: the left) */
    float act = 0.0f;
    int side = 0;
    if (speed > 1.0f) {
        for (int k = 0; k < kAheadCount; k++) {
            const int m = wheels_out(car, kAhead[k], speed, heading, turn, surface);

            if (bits(m) >= kWheelsOut) {
                act = kAheadWeight[k];
                side = bits(m & 5) - bits(m & 10);
                break;
            }
        }
    }
    const bool sliding = fabsf(slip) > kSlideAngle;
    const float brkIn = ai->brake;

    /* the steering offset toward the side away from the edge */
    {
        const float target = act > 0.0f && side != 0 ? (side > 0 ? -1.0f : 1.0f) * act * kSteerNudge : 0.0f;
        const float step = kSteerNudgeRate * car->dt;

        if (l->steerOffset < target - step)
            l->steerOffset += step;
        else if (l->steerOffset > target + step)
            l->steerOffset -= step;
        else
            l->steerOffset = target;
    }
    if (act > 0.0f) {
        ai->throttle *= 1.0f - act;
        if (ai->brake < act * kGuardBrake)
            ai->brake = act * kGuardBrake;
    }
    if (sliding && ai->brake > kSlideBrake)
        ai->brake = kSlideBrake;
    if (off >= kWheelsOut && ai->throttle > kOffThrottle)
        ai->throttle = kOffThrottle;
    if (act <= 0.0f && off < kWheelsOut && !(sliding && brkIn > kSlideBrake) && l->steerOffset == 0.0f)
        return;
    if (l->acted == 0 || speed < l->minSpeed)
        l->minSpeed = speed;
    l->acted++;
}

void pc_autopilot_license_steer(RaceCarState *car)
{
    LicCar *l = lic(car);
    DynCarState *st = &car->st;

    if (l == NULL || !l->driving || l->steerOffset == 0.0f)
        return;
    st->steer += l->steerOffset;
}

#endif /* !_WIN32 */
