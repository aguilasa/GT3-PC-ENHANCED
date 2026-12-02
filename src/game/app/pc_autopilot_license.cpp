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
#include "game/race/ai/T368_enemy_lines.h"              /* CourseLines, Line, LineNode */
#include "game/race/ai/T369_line_select.h"              /* lines_select */
#include "game/race/ai/T371_line_segment.h"             /* line_point_at */
#include "game/race/dynamics/T305_dynamics_conductor.h" /* DynamicsConductor (getRules, isDirtCourse) */
#include "game/race/dynamics/T326_race_rule_options.h"  /* RaceRuleOptions (licenseType, laps) */
#include "game/race/dynamics/dynamics_conductor_internal.h" /* car_stopped_in_box */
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

/* The stop in the box: the racing line, the scan's step along it and across
 * it (m), how far across it is probed (m each side), and the distance to
 * the stop point (m) within which the guard leaves the brake to the stop. */
constexpr int   kRacingLine = 6;
constexpr float kBoxStep = 0.25f;
constexpr float kBoxAcrossStep = 0.1f;
constexpr float kBoxAcross = 15.0f;
constexpr float kBoxNear = 30.0f;
/* the car's centre kept this far (m) inside the box's ends along the line
 * (half a long car, plus the wheels' contact) */
constexpr float kBoxInside = 3.0f;
/* the approach to the box: the braking it plans with toward the box's
 * middle (m/s^2; the cars of B-1 and B-2 brake at about 14), the slowest
 * speed short of the box (m/s: 10 km/h, the Pod race's) */
constexpr float kStopDecel = 10.0f;
constexpr float kStopCrawl = 2.777778f;
/* car_stopped_in_box's attr2 bit and speed (1 km/h, m/s) */
constexpr int   kBoxAttr2 = 4;
constexpr float kKmh1 = 0.2777778f;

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
    bool  boxKnown;                             /* a stop test's box found (the stop point below) */
    float stopX, stopY;                         /* the braking point: slack beyond the middle on the racing line */
    float stopAt;                               /* the middle's course distance */
    float stopSlack;                            /* m short of it the car may stop (still on the box) */
    bool  stopLogged;                           /* the "stopped at" line written */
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

/* The road's attr2 under (x, y) (world axes, z up) at height z; -1 off the
 * road.  *sector is the hint, updated (-1: every sector of the cell). */
int attr2_at(RaceCourse *course, int *sector, float x, float y, float z)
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
        return -1;
    *sector = c.sector;
    return c.attr2;
}

/* A stop test's box: the first run of the racing line's points (every
 * kBoxStep m over the lap) on the box's triangles; its middle is the stop
 * point. */
void scan_box(RaceCarState *car, LicCar *l)
{
    DynamicsConductor *dc = car->dc;
    CourseLines *cl = dc->GetEnemyLineProcessorOld();
    RaceCourse *course = car->course;

    if (course == NULL || cl->data == NULL || lines_select(cl, kRacingLine) != kRacingLine) {
        pclog::write("%s: stop box: no racing line (car %d)", prefix(car), (int)car->st.carIndex);
        return;
    }
    const float lap = course->getLapLength();
    int sector = -1;
    int hint = 0;
    float from = -1.0f, to = -1.0f;
    for (float d = 0.0f; d < lap; d += kBoxStep) {
        float x, y, h;
        const int node = line_point_at(cl, kRacingLine, hint, d, &x, &y, &h);

        if (node < 0)
            continue;
        hint = node;
        const int a = attr2_at(course, &sector, x, y, h);
        if (a >= 0 && (a & kBoxAttr2) != 0) {
            if (from < 0.0f)
                from = d;
            to = d;
        } else if (from >= 0.0f) {
            break;                                  /* the run's end */
        }
    }
    if (from < 0.0f) {
        pclog::write("%s: stop box: none on the racing line (car %d, lap %.1f m)", prefix(car),
                     (int)car->st.carIndex, (double)lap);
        return;
    }
    const float mid = (from + to) * 0.5f;
    l->stopSlack = (to - from) * 0.5f - kBoxInside;
    if (l->stopSlack < 0.0f)
        l->stopSlack = 0.0f;
    float x, y, h, x1, y1, h1;
    const int node = line_point_at(cl, kRacingLine, hint, mid, &x, &y, &h);
    line_point_at(cl, kRacingLine, node < 0 ? 0 : node, mid + 1.0f, &x1, &y1, &h1);
    RunwayPos q;
    q.x = x;                                        /* the runway's axes: (x, height, -y) */
    q.y = h;
    q.z = -y;
    q.sector = sector;
    {
        float hx;                                   /* the braking point: the box's far part */

        line_point_at(cl, kRacingLine, node < 0 ? 0 : node, mid + l->stopSlack, &l->stopX, &l->stopY, &hx);
    }
    l->stopAt = course->getLapDistance(&q);
    l->boxKnown = true;

    /* the box across the line at the stop point (left: +) */
    float ax = -(y1 - y), ay = x1 - x;
    const float al = sqrtf(ax * ax + ay * ay);
    float left = 0.0f, right = 0.0f;
    if (al > 1e-3f) {
        ax /= al;
        ay /= al;
        for (int side = -1; side <= 1; side += 2) {
            int sec = sector;
            float edge = 0.0f;

            for (float o = kBoxAcrossStep; o <= kBoxAcross; o += kBoxAcrossStep) {
                const int a = attr2_at(course, &sec, x + side * o * ax, y + side * o * ay, h);

                if (a < 0 || (a & kBoxAttr2) == 0)
                    break;
                edge = o;
            }
            if (side < 0)
                right = edge;
            else
                left = edge;
        }
    }
    pclog::write("%s: stop box at %.2f m (car %d: racing line %.2f .. %.2f m, %.2f m long, line distance %.2f; "
                 "across %.1f m right .. %.1f m left of the line; braking point %.2f %.2f; stop from %.2f m short)",
                 prefix(car), (double)l->stopAt, (int)car->st.carIndex, (double)from, (double)to,
                 (double)(to - from), (double)mid, (double)right, (double)left, (double)l->stopX, (double)l->stopY,
                 (double)l->stopSlack);
}

/* The frame a stop test ends: where the car stands, against the box. */
void log_stopped(RaceCarState *car, LicCar *l)
{
    DynCarState *st = &car->st;
    int wheels = 0;
    float kmh = 0.0f;

    if (l->stopLogged || !l->boxKnown)
        return;
    l->stopLogged = true;
    for (int i = 0; i < 4; i++)
        if (car->contact[i].attr2 & kBoxAttr2)
            wheels++;
    const int in = car_stopped_in_box(car, &kmh);
    const float v = sqrtf(st->vel[0] * st->vel[0] + st->vel[1] * st->vel[1] + st->vel[2] * st->vel[2]);
    pclog::write("%s: stopped at %.2f m (car %d: box at %.2f m, %+.2f m; wheels on the box %d; %.2f km/h; "
                 "car_stopped_in_box %d; clock %u)",
                 prefix(car), (double)st->lapDistance, (int)st->carIndex, (double)l->stopAt,
                 (double)(st->lapDistance - l->stopAt), wheels, (double)(v / kKmh1), in, (unsigned)car->dc->clock);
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
        if (c->type == 1)
            scan_box(car, l);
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
    if (l->boxKnown)
        car->ai.unk_AE = 0;                     /* the stop's approach (T366) left to the next take */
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

    if (l == NULL)
        return;
    if (l->boxKnown)
        car->ai.unk_AE = 0;                     /* the stop's state T366 kept for this car */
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
        log_stopped(car, l);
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
    /* near the box the stop's braking stands */
    const bool stopNear = l->boxKnown && fabsf(l->stopAt - st->lapDistance) < kBoxNear;
    if (sliding && ai->brake > kSlideBrake && !stopNear)
        ai->brake = kSlideBrake;
    if (off >= kWheelsOut && ai->throttle > kOffThrottle)
        ai->throttle = kOffThrottle;
    if (act <= 0.0f && off < kWheelsOut && !(sliding && brkIn > kSlideBrake && !stopNear) && l->steerOffset == 0.0f)
        return;
    if (l->acted == 0 || speed < l->minSpeed)
        l->minSpeed = speed;
    l->acted++;
}

int pc_autopilot_license_stop(const RaceCarState *car, float *x, float *y, float *at, float *slack)
{
    const LicCar *l = lic(car);

    if (l == NULL || !l->driving || !l->boxKnown)
        return 0;
    *x = l->stopX;
    *y = l->stopY;
    *at = l->stopAt;
    *slack = l->stopSlack;
    return 1;
}

float pc_autopilot_license_stop_speed(const RaceCarState *car, float d)
{
    const LicCar *l = lic(car);
    const float still = (l != NULL ? l->stopSlack : 0.0f) + 0.5f;

    if (d < still)
        return 0.0f;
    const float v = sqrtf(2.0f * kStopDecel * (d - 0.5f));
    return v > kStopCrawl ? v : kStopCrawl;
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
