/* pc_autopilot_license.cpp - the autopilot in a licence test
 * (pc_autopilot_license.h).  No original: new PC code, Linux only. */
#ifndef _WIN32
#include "game/app/pc_autopilot_license.h"
#include "game/car/physics/T302_car_state.h"            /* RaceCarState, DynCarState, AIDriver */
#include "game/car/physics/T342_car_input.h"            /* CarInput (the human trace) */
#include "game/car/physics/T284_car_param.h"            /* CarDynamics_getTyre */
#include "game/car/physics/T347_ground_surface.h"       /* ground_is_off_course */
#include "game/course/T179_course_data.h"               /* CourseData (runway, objs) */
#include "game/course/T457_runway.h"                    /* Runway (objectCount, objects) */
#include "game/car/physics/T167_rigid_body.h"           /* GadgetDesc, RigidBodyManager::GetGadgetShape */
#include "game/data/T489_car_database.h"                /* db_race_name, race_name_split */
#include "game/race/core/T125_race_organization.h"      /* RaceOrganization (raceCode, getTargetTime) */
#include "game/race/core/T153_race_course.h"            /* RaceCourse::getContact, RunwayContact */
#include "game/race/core/T413_race_input.h"             /* RaceInput (replayMode) */
#include "game/race/ai/T368_enemy_lines.h"              /* CourseLines, Line, LineNode */
#include "game/race/ai/T369_line_select.h"              /* lines_select */
#include "game/race/ai/T371_line_segment.h"             /* line_point_at */
#include "game/race/ai/T367_ai_line.h"                  /* ai_step_speed */
#include "game/app/pc_course_pick.h"                    /* pc_race_laps */
#include "game/data/T484_race_database.h"               /* RaceDataBase (event->numberOfLaps) */
#include "game/race/dynamics/T305_dynamics_conductor.h" /* DynamicsConductor (getRules, isDirtCourse) */
#include "game/race/dynamics/T326_race_rule_options.h"  /* RaceRuleOptions (licenseType, laps) */
#include "game/race/dynamics/dynamics_conductor_internal.h" /* car_stopped_in_box */
#include "game/race/race_cars.h"                        /* PC_RACE_CARS_MAX */
#include "game/save/T429_game_status.h"                 /* getGameStatus (the direct start's day) */
#include "game/save/T427_menu_status.h"                 /* MenuStatus::setEvent */
#include "game/app/pc_challenge.h"                      /* pc_challenge_day_passed */
#include "platform/fpu.h"
#include "platform/log.h"
#include "platform/os/win_compat.h"                     /* GetPrivateProfileStringA */
#include "platform/paths.h"                             /* paths::ini_path */

#include <math.h>
#include <stdio.h>
#include <string.h>
#ifdef GT3PC_LICENSE_TUNING
#include <stdlib.h>
#endif

namespace {

constexpr float kMsToKmh = 3.6f;

/* The safe profile: the braking margin (AIParams.brakeScale at least this),
 * the lift beyond the steering limit (slideThrottle times this) and the
 * steering speed (steerRate times this).  slideBrake, the brake beyond the
 * steering limit, is left as it is: the licence tests' drivers have it at 0,
 * which a factor keeps at 0, and a brake there would change the tests'
 * results. */
constexpr float kSafeBrakeScale = 1.10f;
constexpr float kSafeSlide = 1.3f;
constexpr float kSafeSteerRate = 0.95f;

/* The guard: the times ahead (s) and how hard each one acts (0..1) when two
 * or more wheels come out there; the brake at the hardest; the steering
 * moved away from the side the wheels come out on (rad at the hardest, and
 * its speed, rad/s); the brake at most kSlideBrake while the car slides
 * (its body slip angle above kSlideAngle, rad); the throttle at most
 * kOffThrottle while two or more wheels are off the course (with the gold
 * path, slow and the nose to the course, kGrassThrottle: below). */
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

/* The pylons: at most the rigid body pool's; those whose racing line
 * distance is within kPylonNear m of the car's are checked by the guard. */
constexpr int   kMaxPylons = 100;
constexpr float kPylonNear = 60.0f;
/* The slalom path: over each stretch of the racing line with lone pylons
 * on the road or within kPathNearRoad m of its edge - no other such pylon
 * within kPathRow m along the line on its side: a row of cones is a gate
 * the racing line already rounds, the computer's own speeds holding - at
 * least kPathMinPylons of them (pylons kPathGap m or more apart along the
 * line start a new stretch; kPathBefore m before the first and kPathAfter
 * m past the last), every kPathStep m, the road across the line
 * (probed every kPathProbe m up to kPathWide m each side) less kPathEdge m
 * (the course-out rule wants all four wheels off: the car's centre may
 * come near the edge), and round each pylon (kPathPylonLong m along the
 * line each side of it) kPathClear m from its centre, on the line's side
 * of it.  The path is the racing line bent into that corridor and
 * straightened as far as it allows (straighten), joining the line at both
 * ends. */
constexpr float kPathStep = 4.0f;
constexpr int   kPathMax = 1500;
constexpr int   kPathSegs = 16;
constexpr float kPathGap = 250.0f;
constexpr float kPathNearRoad = 4.0f;
constexpr float kPathRow = 20.0f;
constexpr int   kPathMinPylons = 6;
constexpr float kPathBefore = 150.0f;
constexpr float kPathAfter = 100.0f;
constexpr float kPathProbe = 0.25f;
constexpr float kPathWide = 30.0f;
constexpr float kPathEdge = 0.3f;
constexpr float kPathClear = 2.5f;
constexpr float kPathPylonLong = 3.5f;
constexpr int   kPathStride = 16;
constexpr int   kPathPasses = 600;
/* the aim on the path: the path's own point kPathLook s of the car's speed
 * ahead (at least kPathLookMin m), times kPathLookScale (the parameter's
 * default) - a near point on the path itself steers the car back onto it;
 * the computer's look-ahead (about 0.8 s) cut the path's bends and lagged
 * the car behind them until it slid */
constexpr float kPathLook = 0.4f;
constexpr float kPathLookMin = 12.0f;
constexpr float kPathLookScale = 1.0f;

/* The speed on the slalom path: at each of its points, the speed a
 * lateral acceleration of kCapLat m/s^2 holds on its curvature (over
 * kCapSpan points each side); the car's cap is the lowest of those within
 * kCapReach m ahead, less a kCapDecel m/s^2 braking over the distance to
 * each.  On the path the cap stands for the racing line's corner speeds:
 * under it less kCapBand m/s, full throttle and no brake; within the band
 * the throttle eased; over it no throttle and the brake at kCapBrakeGain
 * per m/s over it (at least kCapBrakeMin). */
constexpr int   kCapSpan = 3;
constexpr float kCapLat = 16.0f;
constexpr float kCapDecel = 7.0f;
constexpr float kCapReach = 250.0f;
constexpr float kCapBrakeGain = 0.15f;
constexpr float kCapBrakeMin = 0.15f;
constexpr float kCapBand = 2.0f;

/* The computer's corner speeds (AIParams.cornerScale) times kCornerScale
 * while the autopilot drives; the share of the guard's steering offset
 * carried into the next frame's steering (kGuardCarry 1, the computer
 * steering on from the car's), the rest taken off again before the
 * computer steers (0: all of it).  Both defaults leave the computer and
 * the guard as they were. */
constexpr float kCornerScale = 1.0f;
constexpr float kGuardCarry = 1.0f;
/* the pace step's default: the computer's corner speeds as they are */
constexpr int   kPaceStep = 0;

/* The parameters' defaults (a test without a table entry) and the table:
 * one entry per test, by its race code. */
constexpr PcLicenseParams kDefaultParams = { kCapLat, kPathClear, kPathLookScale, kSafeBrakeScale, kCornerScale,
                                             kGuardCarry, false, kPaceStep };
struct ParamEntry {
    const char     *race;
    PcLicenseParams p;
};
constexpr ParamEntry kParamTable[] = {
    { "LIB0006", { 16.0f, 2.0f, 1.2f, 1.1f, 1.0f, 1.0f, false, 0 } }, /* the slaloms: the path 2 m from the pylons */
    { "LIB0007", { 16.0f, 2.0f, 1.2f, 1.1f, 1.0f, 1.0f, false, 0 } },
    /* the slow ones the search took under bronze, confirmed by a clean run */
    { "L0A0008", { 16.0f, 2.5f, 1.0f, 1.1f, 0.8f, 1.0f, false, 0 } },
    { "L0R0001", { 16.0f, 2.5f, 1.0f, 1.1f, 1.2f, 1.0f, false, 0 } },
    { "L0S0007", { 16.0f, 2.5f, 1.0f, 0.792f, 0.88f, 1.0f, false, 0 } },
    /* passed by the computer on its own and slow in the licence mode: off
     * (on with the gold path where the test has a table) */
    { "L0A0002", { kCapLat, kPathClear, kPathLookScale, kSafeBrakeScale, kCornerScale, kGuardCarry, true, kPaceStep } },
    { "L0A0003", { kCapLat, kPathClear, kPathLookScale, kSafeBrakeScale, kCornerScale, kGuardCarry, true, kPaceStep } },
    { "LIA0005", { kCapLat, kPathClear, kPathLookScale, kSafeBrakeScale, kCornerScale, kGuardCarry, true, kPaceStep } },
    { "L0S0006", { kCapLat, kPathClear, kPathLookScale, kSafeBrakeScale, kCornerScale, kGuardCarry, true, kPaceStep } },
    { NULL, kDefaultParams },                   /* the end */
};

/* The gold path (pc_autopilot_license.h): at most kGoldMax points; the
 * points ahead within kGoldReach m brake the car toward their speeds, at
 * kGoldDecelShare of the measured deceleration (m/s^2: kGoldDecel at
 * first - the cars of B-1 and B-2 brake at about 14 -, then a running mean
 * of the car's, a frame weighing kGoldDecelMean, while the brake is at
 * kGoldMeasureBrake or more and the throttle 0, each frame's within
 * kGoldDecelMin .. kGoldDecelMax).  Under the cap full throttle; to
 * kGoldOver m/s over it the throttle eased to 0; beyond, no throttle and
 * the brake: kGoldCurveBrake over a point's braking curve
 * (the planned braking's margin brings the car back under it),
 * kGoldHoldGain per m/s (at least kGoldHoldMin) over a held speed. */
constexpr int   kGoldMax = 64;
constexpr float kGoldReach = 250.0f;
constexpr float kGoldDecel = 10.0f;
constexpr float kGoldDecelShare = 0.85f;
constexpr float kGoldDecelMean = 0.1f;
constexpr float kGoldMeasureBrake = 0.9f;
constexpr float kGoldDecelMin = 4.0f;
constexpr float kGoldDecelMax = 14.0f;
constexpr float kGoldOver = 0.5f;
constexpr float kGoldCurveBrake = 1.0f;
constexpr float kGoldHoldGain = 0.15f;
constexpr float kGoldHoldMin = 0.15f;

/* A gold-path point: its mark, the sum of the bits below, names what the
 * guard does on the stretch from it to the next point (none past the last
 * one; nothing changes elsewhere):
 *   kGoldMarkKerb: kerb or grass allowed - wheels seen out ahead only cut
 *     the throttle, the guard adds no brake;
 *   kGoldMarkGrass: grass on purpose - wheels off the course do not cap the
 *     throttle at kOffThrottle (the guard's other actions as elsewhere);
 *   kGoldMarkWall: the wheels ahead also out where their path, or the body's
 *     side beyond them (kBodyMargin), crosses a solid wall of the course (a
 *     guard-rail or a pillar the road's surface does not show);
 *   kGoldMarkDirtLift: on dirt, the throttle at most kDirtSlideThrottle while
 *     the car slides (its body slip angle above kSlideAngle);
 *   kGoldMarkDirtLine: on dirt, a dirt line over the stretch (below);
 *   kGoldMarkPointLine: on a course that is not dirt, a point line over the
 *     stretch (below);
 *   kGoldMarkManualBox: the launch and the upshifts of a manual box (below);
 *   kGoldMarkBrake: the human's braking point - until the car reaches it,
 *     no braking toward it or toward any point after it (up to the next
 *     point so marked) acts, and where nothing else holds a speed the
 *     throttle is held full (kGoldOpen): the car brakes from its metre on,
 *     not earlier at the planned share of the measured deceleration;
 *   kGoldMarkLift: a lift with no brake (the white dashes the licence
 *     course paints where the gold run only lifts) - on the stretch the
 *     throttle is 0 and neither the gold path nor the computer brakes (the
 *     guard's wheels-out braking still acts).
 * A point whose target speed is 0 holds none: no target on the stretches
 * from and to it, no braking toward it (a table may mark stretches and leave
 * the speeds to the computer). */
enum GoldMark {
    kGoldMarkNone = 0,
    kGoldMarkKerb = 1,
    kGoldMarkGrass = 2,
    kGoldMarkWall = 4,
    kGoldMarkDirtLift = 8,
    kGoldMarkDirtLine = 16,
    kGoldMarkPointLine = 32,
    kGoldMarkManualBox = 64,
    kGoldMarkBrake = 128,
    kGoldMarkLift = 256,
};
/* The first frame braking within kGoldBrakeLook m before a point marked
 * kGoldMarkBrake (or on past it, up to kGoldBrakeLook m) is logged once
 * per point and run: where the car's braking starts against the mark (the
 * gold path's or the computer's, not the guard's wheels-out braking). */
constexpr float kGoldBrakeLook = 20.0f;
/* the cap held before a human braking point where nothing else holds one
 * (m/s): above any car's speed, so the throttle stays full */
constexpr float kGoldOpen = 1000.0f;
/* A test whose licence mode is off drives in it with the gold path on; for
 * it, and for a test whose table marks a human braking point
 * (kGoldMarkBrake), the gold path on puts the safe profile's braking margin
 * (AIParams.brakeScale) at least this, not the parameters' brake. */
constexpr float kGoldBrakeScale = 1.0f;
/* The manual box (kGoldMarkManualBox).  The computer drives the automatic:
 * a car in a control mode shifts by transmission mode 0 whatever the
 * player's (car_select_gear, T343); from a standstill its clutch waits for
 * 3/4 of the rev limit (car_input_ai, T358), and each upshift, over the rev
 * limit, frees the engine until it comes down to the wheels' speed in the
 * new gear with the throttle shut (CLUTCH_SHIFT, car_clutch_state and
 * car_engine_speed, T296): B-1's car stands still at the start and gets
 * no drive through its 1-2 and 2-3 shifts.  On the
 * stretch, standing (under kBoxStanding m/s) with the clutch free and the
 * throttle open, the clutch goes in at once (it takes hold once the engine
 * is over its idle); and with the clutch locked and the throttle over
 * kBoxThrottle, no brake, kBoxMargin rpm under the rev limit, the guard
 * shifts up itself the way GT3's manual modes 3 and 6 do (car_engine_speed,
 * T296): the clutch kept locked and the axles spun to the engine's speed in
 * the new gear; the box then holds the gear kBoxHold frames, as after its
 * own shifts.  Not on an electric, CVT or clutchless box. */
constexpr float kBoxStanding = 1.0f;
constexpr float kBoxThrottle = 0.25f;
constexpr int   kBoxMargin = 50;
constexpr int   kBoxHold = 12;
/* the throttle's limit while the car slides on dirt (kGoldMarkDirtLift) */
constexpr float kDirtSlideThrottle = 0.3f;
/* A dirt line (kGoldMarkDirtLine, laid at the take): the slalom path's
 * least curved way (build_path) from the point to the next one, through the
 * course's surface with the car's centre at least kDirtLineEdge m inside
 * its edges (no pylons on a rally stretch); its curvature's speeds at
 * kDirtLineLat m/s^2 lateral (the slalom path's braking to them) stand for
 * the computer's, and the aim is the line's point kDirtLineAim times
 * kPathLook of the speed ahead.  On it the steering is the computer's own
 * rule (T366: toward the yaw rate of the arc through the aim, plus the
 * front wheels' velocity angle; its steerRate) turned both ways - it also
 * steers out of a turn the car makes faster than wanted, where the
 * computer only follows the front wheels - with its steerGain times
 * kDirtSteerGain, the wanted yaw rate less kDirtSlipYaw (rad/s per rad)
 * times the body slip angle (a car already sideways is not turned further
 * in), and the correction held to the front tyres' peak slip angle (on
 * asphalt the computer's own limit, which it drops on dirt). */
constexpr float kDirtLineEdge = 0.0f;
constexpr float kDirtLineLat = 24.0f;
constexpr float kDirtLineAim = 1.2f;
constexpr float kDirtSteerGain = 2.0f;
constexpr float kDirtSlipYaw = 2.0f;
/* A point line (kGoldMarkPointLine, laid at the take on a course that is not
 * dirt): the racing line from the point to the next walked every kPointWalk
 * m of the course distance and a point taken every kPointStep m of its own
 * length (the course distance runs unevenly through a hairpin: in IA-8's G
 * the car travels 50 m while it moves 20); across each point the road less
 * kPointEdge m each side (the car's centre that far inside: its wheels on
 * the course) and, by a pylon, the slalom path's clearance; within that the
 * least curved way (straighten), joining the racing line at both ends.  The
 * car follows it by its position, not by the course distance: the point
 * nearest to it (looked for from the last one) and its length along the
 * line there.  Its speeds: each point's from the line's curvature over
 * kPointSpan points each side at kPointLat m/s^2 lateral, and the braking to
 * each point ahead within kGoldReach m as the gold path's (kGoldDecelShare of
 * the measured deceleration), from kGoldReach m before the line too; they
 * stand for the gold path's where lower.  The aim: the line's point
 * kPointAim times kPathLook of the speed ahead (at least kPathLookMin m). */
constexpr float kPointWalk = 0.25f;
constexpr float kPointStep = 3.0f;
constexpr float kPointEdge = 1.5f;
constexpr float kPointLat = 13.0f;
constexpr int   kPointSpan = 3;
constexpr float kPointAim = 1.0f;
constexpr int   kPointMax = 600;
constexpr int   kPointLines = 4;
constexpr int   kPointPin = 3;                 /* points at each end held on the racing line */
constexpr int   kPointSeek = 12;               /* points looked at ahead of the last nearest one */
/* Wheels off the course with the gold path on: below kGrassSpeed (m/s)
 * and with the car's nose within kGrassAim rad of the computer's aim (the
 * course ahead), the throttle is held at kGrassThrottle, not kOffThrottle:
 * enough to drive back onto the course from the grass. */
constexpr float kGrassSpeed = 16.6666667f;     /* 60 km/h */
constexpr float kGrassAim = 0.5f;
constexpr float kGrassThrottle = 0.6f;
struct GoldPoint {
    float at;                                   /* course distance, m */
    float kmh;                                  /* the target speed, km/h (times the table's scale) */
    float off;                                  /* the offset from the racing line, m (left: +) */
    int   gear;                                 /* the gear the human used (0: none given); logged only */
    int   mark;                                 /* GoldMark bits */
};
/* A point line's stretch: its points ptX/ptY/ptS/ptV[first .. first + count). */
struct PointLine {
    float from, to;                             /* the course distances it was laid over */
    int   first, count;
    bool  done;                                 /* the car went past its end this run */
};
struct GoldTable {
    const char      *race;
    float            scale;                     /* on every target speed */
    int              count;
    const GoldPoint *points;
};
/* The tables, by race code (a test without one drives as without the gold
 * path).  Each point's speed and instant are a gold run's, read from the
 * licence videos (the HUD's km/h at a video time, "game" the test's clock);
 * its metre is the course distance of that instant: the HUD speed
 * integrated over the clock and stretched piecewise between references the
 * run's log places - the start, the pylons the video times, the finish.
 * "error" is the integrated metre less the log's at a reference (raw) and,
 * at a pylon, the stretched metre less the log's when the pylon itself is
 * left out (its neighbours predicting it). */

/* IA-7, Complex String, Skyline GT-R V-spec II: five alternate bends (C1-C5)
 * with pairs of pylons on the grass inside each, taken by the human in 4th at
 * 175-188 km/h without the brake, the inner wheels on the kerb; then a lift
 * before the final straight.  The calibration: video L, game = L - 492.23 s,
 * the finish (2054.0 m) -58.8 m raw; the hairpin past the table is left to
 * the computer (a table point there took the car off at its apex).  The
 * offsets: twice the line 2.5 m inside the bend's first and last pylon (C4,
 * whose pylons lie at the racing line's edge: 1 m and 0.5 m right of the
 * line, twice), 15 m before the pylon - the car lags its aim, and on the
 * plain offsets at the pylons it passed up to 10 m wide of them.  Every
 * stretch kerb allowed, up to the lift.  Scale 0.99: the run clean and the
 * quickest of 0.98, 0.99 and 1.0 (48.606, 48.422 and 48.458 s). */
constexpr GoldPoint kGoldIA7[] = {
    { 125.3f, 162.0f, 0.0f, 4, kGoldMarkKerb },  /* "Troca para 4a" L 8:15 (game 2.8): 124.9 m stretched between
                                                    the start and C1 (C1 -1.2 m stretched) */
    { 579.2f, 184.0f, 0.0f, 4, kGoldMarkKerb },  /* "Chegada ao C1" L 8:24 (game 11.8): 578.8 m, the same stretch
                                                    (C1 -1.2 m stretched) */
    { 686.5f, 185.0f, 10.1f, 4, kGoldMarkKerb },  /* C1 (left) L 8:26.25 (game 14.0) 185 km/h; pylon 37 at 701.5 m
                                                    (+7.56 m): C1 at 710.6 m, -33.5 m raw, -1.2 m stretched */
    { 705.5f, 184.0f, 5.0f, 4, kGoldMarkKerb },  /* C1 L 8:26.75 (game 14.5) 184 km/h; pylon 39 at 720.5 m (+5.01 m);
                                                    C1 -33.5 m raw, -1.2 m stretched */
    { 867.0f, 184.0f, -3.2f, 4, kGoldMarkKerb }, /* C2 (right) L 8:29.5 (game 17.3) 184 km/h; pylon 40 at 882.0 m
                                                    (-4.11 m): C2 at 891.5 m, -40.6 m raw, -3.5 m stretched */
    { 886.75f, 182.0f, -0.9f, 4, kGoldMarkKerb }, /* C2 L 8:30.25 (game 18.0) 182 km/h; pylon 42 at 901.75 m (-2.94 m);
                                                     C2 -40.6 m raw, -3.5 m stretched */
    { 1049.75f, 183.0f, 8.2f, 4, kGoldMarkKerb }, /* C3 (left) L 8:33.25 (game 21.0) 183 km/h; pylon 43 at 1064.75 m
                                                     (+6.62 m): C3 at 1074.2 m, -40.8 m raw, -1.1 m stretched */
    { 1069.5f, 183.0f, 5.5f, 4, kGoldMarkKerb }, /* C3 L 8:33.75 (game 21.5) 183 km/h; pylon 45 at 1084.5 m (+5.23 m);
                                                    C3 -40.8 m raw, -1.1 m stretched */
    { 1230.75f, 178.0f, -2.0f, 4, kGoldMarkKerb }, /* C4 (right) L 8:36.75 (game 24.5) 178 km/h; pylon 46 at 1245.75 m
                                                      (-1.11 m): C4 at 1255.2 m, -38.9 m raw, +5.1 m stretched */
    { 1250.5f, 178.0f, -1.0f, 4, kGoldMarkKerb }, /* C4 L 8:37.5 (game 25.3) 178 km/h; pylon 48 at 1265.5 m (-0.48 m);
                                                     C4 -38.9 m raw, +5.1 m stretched */
    { 1413.0f, 180.0f, 3.7f, 4, kGoldMarkKerb }, /* C5 (left) L 8:40.25 (game 28.0) 180 km/h; pylon 49 at 1428.0 m
                                                    (+4.36 m): C5 at 1437.3 m, -47.1 m raw, -3.7 m stretched */
    { 1432.5f, 178.0f, 2.7f, 4, kGoldMarkKerb }, /* C5 L 8:41.0 (game 28.8) 178 km/h; pylon 51 at 1447.5 m (+3.85 m);
                                                    C5 -47.1 m raw, -3.7 m stretched */
    { 1531.8f, 177.0f, 0.0f, 4, kGoldMarkNone }, /* "Direita antes da reta final" L 8:42.5 (game 30.27) 177 km/h:
                                                    1531.4 m stretched between C5 and the finish (-58.8 m raw) */
    { 1568.4f, 0.0f, 0.0f, 4, kGoldMarkNone },   /* its end, L 8:43.25 (game 31.02) 168 km/h: 1568.0 m, the same
                                                    stretch; no speed held past the lift, the computer brakes for
                                                    the hairpin */
};

/* IB-6, Complex String, RUF RGT with the aids on: eight bends, each with one
 * pylon inside past the kerb, 2.0 s apart, flat out in 3rd and 4th at
 * 157-180 km/h with the inner wheels on the kerb.  The calibration: video Y,
 * stopwatch = Y - 25:10.7, the speed every second from 25:11 to 25:34; the
 * cones are pylons 2-9; the finish (1072.7 m) +16.8 m raw.  From the first
 * cone on, no offset (the slalom path steers) and kerb allowed up to the
 * last point.  Scale 0.97: 25.002 s, bronze.
 * Before the first cone, from 32.7 to 197.0 m, the points are the disc's demo
 * (LIB0006, played on the port): its speed (divided by the table's scale, so
 * the car aims at the demo's own), offset and gear, a row every 40 m driven. */
constexpr GoldPoint kGoldIB6[] = {
    { 32.7f, 113.8f, -0.01f, 2, kGoldMarkNone },
    { 72.8f, 128.4f, 0.64f, 3, kGoldMarkNone },
    { 114.1f, 139.9f, 2.15f, 3, kGoldMarkNone },
    { 155.6f, 150.2f, 4.25f, 3, kGoldMarkNone },
    { 197.0f, 159.0f, 2.17f, 3, kGoldMarkNone },
    { 223.25f, 157.0f, 0.0f, 3, kGoldMarkKerb }, /* cone 1 (right) Y 25:16.3 (stopwatch 5.6) 157-160 km/h; pylon 2:
                                                    222.9 m, -14.4 m raw, -8.9 m stretched */
    { 317.5f, 167.0f, 0.0f, 3, kGoldMarkKerb },  /* cone 2 (left) Y 25:18.5 (7.8) 167; pylon 3: -8.2 m raw, +3.3 m */
    { 411.25f, 166.0f, 0.0f, 3, kGoldMarkKerb }, /* cone 3 (right) Y 25:20.5 (9.8) 166; pylon 4: -8.6 m, +1.3 m */
    { 508.25f, 167.0f, 0.0f, 3, kGoldMarkKerb }, /* cone 4 (left) Y 25:22.5 (11.8) 167; pylon 5: -11.6 m, -0.4 m */
    { 603.5f, 167.0f, 0.0f, 3, kGoldMarkKerb },  /* cone 5 (right) Y 25:24.5 (13.8) 167; pylon 6: -13.7 m, -1.2 m */
    { 696.5f, 168.0f, 0.0f, 4, kGoldMarkKerb },  /* cone 6 (left) Y 25:26.5 (15.8) 168, 4th; pylon 7: -13.3 m, -0.7 m */
    { 790.75f, 175.0f, 0.0f, 4, kGoldMarkKerb }, /* cone 7 (right) Y 25:28.5 (17.8) 175; pylon 8: -11.5 m, -0.7 m */
    { 886.0f, 180.0f, 0.0f, 4, kGoldMarkKerb },  /* cone 8 (left) Y 25:30.5 (19.8) 180; pylon 9: -8.3 m, -5.8 m */
    { 953.6f, 189.0f, 0.0f, 4, kGoldMarkKerb },  /* "reta final" Y 25:32 (21.3) 189: 953.2 m stretched between cone
                                                    8 and the finish (+16.8 m raw) */
    { 1000.5f, 194.0f, 0.0f, 4, kGoldMarkKerb }, /* Y 25:33 (22.3) 194: 1000.1 m, the same stretch (+16.8 m) */
    { 1048.7f, 199.0f, 0.0f, 4, kGoldMarkNone }, /* Y 25:34 (23.3) 199: 1048.3 m, the same stretch (+16.8 m) */
};

/* IB-7, the same course and pylons with the aids off: the human holds the
 * same 165-180 km/h.  The calibration: video Y (the good attempt), stopwatch
 * = Y - 26:07.8, the speed every second from 26:08 to 26:31; only cones 1
 * and 2 have an instant of their own (pylons 2 and 3), so cones 3-8 are
 * pylons 4-9 at the speed of the per-second reading whose stretched metre
 * (between cone 2 and the finish, 1072.7 m, +13.6 m raw) is nearest.  No
 * offset: the slalom path steers.  Every stretch kerb allowed.  Scale 0.95:
 * the run clean and quicker than at 0.94 and 0.96 (25.175 against 25.334
 * and 25.233 s); at 0.97 the car left the course at 755 m. */
constexpr GoldPoint kGoldIB7[] = {
    { 223.25f, 157.0f, 0.0f, 3, kGoldMarkKerb }, /* cone 1 (right) Y 26:13 (stopwatch 5.2) 157 km/h; pylon 2:
                                                    222.9 m, -34.6 m raw, -25.4 m stretched */
    { 317.5f, 169.0f, 0.0f, 3, kGoldMarkKerb },  /* cone 2 (left) Y 26:15.5 (7.7) 169; pylon 3: -14.9 m raw,
                                                    +13.7 m stretched */
    { 411.25f, 171.0f, 0.0f, 3, kGoldMarkKerb }, /* pylon 4 (cones 3-5, Y 26:17-26:21, 165-171): 171 at
                                                    26:17 and 26:18 (9.2, 10.2 s; 385.2 and 431.0 m);
                                                    cone 2 +13.7 m stretched, the finish +13.6 m raw */
    { 508.25f, 165.0f, 0.0f, 3, kGoldMarkKerb }, /* pylon 5: 169 and 165 at 26:19 and 26:20 (11.2, 12.2 s; 476.5
                                                    and 521.2 m);
                                                    cone 2 +13.7 m stretched, the finish +13.6 m raw */
    { 603.5f, 168.0f, 0.0f, 3, kGoldMarkKerb },  /* pylon 6: 169 and 168 at 26:21 and 26:22 (13.2, 14.2 s; 565.9
                                                    and 611.0 m);
                                                    cone 2 +13.7 m stretched, the finish +13.6 m raw */
    { 696.5f, 171.0f, 0.0f, 4, kGoldMarkKerb },  /* pylon 7 (cones 6-8, Y 26:24-26:28, 171-180; 4th from 26:23):
                                                    172 and 171 at 26:23 and 26:24 (15.2, 16.2 s; 656.5 and
                                                    702.5 m);
                                                    cone 2 +13.7 m stretched, the finish +13.6 m raw */
    { 790.75f, 173.0f, 0.0f, 4, kGoldMarkKerb }, /* pylon 8: 175 and 173 at 26:25 and 26:26 (17.2, 18.2 s; 748.8
                                                    and 795.3 m);
                                                    cone 2 +13.7 m stretched, the finish +13.6 m raw */
    { 886.0f, 180.0f, 0.0f, 4, kGoldMarkKerb },  /* pylon 9: 178 and 180 at 26:27 and 26:28 (19.2, 20.2 s; 842.3
                                                    and 890.2 m);
                                                    cone 2 +13.7 m stretched, the finish +13.6 m raw */
    { 939.4f, 184.0f, 0.0f, 4, kGoldMarkKerb },  /* "reta final" Y 26:29 (21.2) 184: 939.0 m;
                                                    cone 2 +13.7 m stretched, the finish +13.6 m raw */
    { 989.3f, 189.0f, 0.0f, 4, kGoldMarkKerb },  /* Y 26:30 (22.2) 189: 988.9 m;
                                                    cone 2 +13.7 m stretched, the finish +13.6 m raw */
    { 1040.8f, 196.0f, 0.0f, 4, kGoldMarkKerb }, /* "chegada" Y 26:31 (23.2) 196: 1040.4 m;
                                                    cone 2 +13.7 m stretched, the finish +13.6 m raw */
    { 1073.1f, 196.0f, 0.0f, 4, kGoldMarkNone }, /* the finish (stopwatch 23.815): 1072.7 m, the log's run;
                                                    the integrated metre +13.6 m raw */
};

/* S-2, Seattle Circuit II, Ford GT40: a kink left under the flyover with the
 * guard-rail tight on the right at its exit (245-260 m), where the computer
 * crashed every time - it braked only inside the kink, one racing-line node
 * ahead.  The human brakes firmly from 192 to 160 km/h just past the 50 m
 * board, holds 160-167 through the apex on the left kerb and stays left of
 * the centre to about 260 m.  The calibration: video L, game = L - 3:05.4,
 * the speeds of the annex's table and of its every-2 s list; from 181.8 m on
 * each metre is the integrated one stretched between the start and the
 * finish (3863.2 m, -157.6 m raw); the kink's peak, the one reference inside
 * it, -38.9 m raw and -31.8 m stretched.  The kink: the human's speeds, the
 * braking point before 205.82 m (where the computer's own braking began),
 * the aim 3 m left of the racing line through the apex and the wall probe
 * from the apex to the exit.  On to game 69.4 s the computer's speeds (a
 * point with no speed).  The bends of 71.4-79.4 s: lower speeds than the
 * human's 168, 118, 76 and 88 km/h, at which the car slid wide and hit the
 * wall at 3174.72 m in an earlier calibration, and two points between the
 * annex's instants.  The run: 93.838 s, bronze (95.0).
 * From 25.7 to 149.8 m the points are the disc's demo (L0S0002, played on the
 * port): its speed, offset and gear, a row every 40 m driven (the demo hits
 * the wall at 249.9 m). */
constexpr GoldPoint kGoldS2[] = {
    { 25.7f, 153.1f, 0.02f, 3, kGoldMarkNone },
    { 66.1f, 165.7f, -0.50f, 3, kGoldMarkNone },
    { 109.2f, 177.9f, -1.00f, 3, kGoldMarkNone },
    { 149.8f, 183.9f, -0.06f, 4, kGoldMarkNone },
    { 181.8f, 192.0f, 0.0f, 3, kGoldMarkNone }, /* "fim da reta (pico)" game 3.73, 192 3rd: 181.8 m; the peak
                                                   -38.9 m raw, -31.8 m stretched */
    { 208.9f, 166.0f, 3.0f, 3, kGoldMarkNone }, /* "ponto de frenagem" game 4.25, 166: 208.9 m; the peak -31.8 m
                                                   stretched; the aim 3 m left (the annex: left of the centre
                                                   to about 260 m) */
    { 221.2f, 160.0f, 3.0f, 3, kGoldMarkWall }, /* "ponto de frenagem" game 4.51, 160 (apex 4.5-4.8 s, 160-162 on
                                                   the left kerb): 221.2 m; the peak -31.8 m stretched */
    { 244.1f, 162.0f, 3.0f, 3, kGoldMarkWall }, /* "saida (muro a direita)" game 5.0, 162: 244.1 m; the peak
                                                   -31.8 m stretched */
    { 272.7f, 167.0f, 0.0f, 3, kGoldMarkNone }, /* "saida (muro a direita)" game 5.6, 167: 272.7 m, stretched
                                                   (the finish -157.6 m raw) */
    { 296.4f, 160.0f, 0.0f, 3, kGoldMarkNone }, /* "sob o viaduto" game 6.1, 160: 296.4 m (finish -157.6 m raw) */
    { 344.4f, 0.0f, 0.0f, 3, kGoldMarkNone },   /* "sob o viaduto" game 7.1, 172: 344.4 m (finish -157.6 m raw);
                                                   no speed held: the computer's to game 69.4 */
    { 3010.2f, 218.0f, 0.0f, 4, kGoldMarkNone }, /* game 69.4, 218 4th: 3010.2 m stretched (the finish -157.6 m
                                                    raw) */
    { 3090.0f, 190.0f, 0.0f, 0, kGoldMarkNone }, /* between game 69.4 (218, 3010.2 m) and 71.4 (168, 3121.9 m), the
                                                    same stretch (finish -157.6 m raw): braking before the turn-in */
    { 3121.9f, 150.0f, 0.0f, 3, kGoldMarkNone }, /* game 71.4, 168 3rd: 3121.9 m (finish -157.6 m raw); 150 */
    { 3160.0f, 125.0f, 0.0f, 0, kGoldMarkNone }, /* between game 71.4 (168, 3121.9 m) and 73.4 (118, 3204.8 m), the
                                                    same stretch (finish -157.6 m raw): the car held off the wall */
    { 3204.8f, 112.0f, 0.0f, 2, kGoldMarkNone }, /* game 73.4, 118 2nd: 3204.8 m (finish -157.6 m raw); 112 */
    { 3317.1f, 72.0f, 0.0f, 2, kGoldMarkNone },  /* game 77.4, 76 2nd (the slowest bend): 3317.1 m (finish
                                                    -157.6 m raw); 72 */
    { 3364.6f, 84.0f, 0.0f, 2, kGoldMarkNone },  /* game 79.4, 88 2nd: 3364.6 m (finish -157.6 m raw); 84 */
    { 3421.6f, 0.0f, 0.0f, 2, kGoldMarkNone },   /* game 81.3, 119 2nd: 3421.6 m (finish -157.6 m raw); no speed
                                                    held: the computer's to the finish */
};

/* R-2, the second half of Smokey Mountain, Corolla, on dirt: the human runs
 * 169-172 km/h in 5th through the covered gallery (about 537-692 m in the
 * annex), on its left half, without lifting, and takes the right-left-right
 * after it at 132-139 km/h in 4th.  On the racing line the computer swung
 * from side to side on full throttle in its slides, about 10 m each way:
 * it hit the gallery's side at 634.76 m, and with the throttle lifted in a
 * slide there (kGoldMarkDirtLift) it finished in 40.214 s, slow against
 * bronze's 31.8; the human's speeds at 0.8, 0.9 and 1.0 took 49.598, 55.787
 * and 49.776 s.  So the table lays a dirt line over the whole run
 * (kGoldMarkDirtLine): the least curved way through the road, its speeds
 * and the dirt line's steering.  The calibration: video Y, game = Y -
 * 57:11.4; one reference, the computer's lowest speed in the gentle bend
 * (232.6 m), -70.7 m raw, none stretched. */
constexpr GoldPoint kGoldR2[] = {
    { 0.0f, 0.0f, 0.0f, 4, kGoldMarkDirtLine }, /* "START" Y game 0.6, 128 km/h 4th (the flying start; integrated
                                                   22 m, the gentle bend -70.7 m raw): the dirt line from the run's
                                                   start */
    { 1250.0f, 0.0f, 0.0f, 5, kGoldMarkNone },  /* "chegada" Y game 28.775, 183, 5th (integrated ~1199 m, the gentle
                                                   bend -70.7 m raw): the line's end, short of the run's finish on
                                                   the asphalt */
};

/* IA-8, Complex String reversed, Skyline GT-R N1: seven bends of decreasing
 * radius (A-G), one lone pylon row inside each of C-G, the human braking
 * short and hard into every one - lows of 162-168, 137-140, 127-130, 107-115,
 * 85-94, 68-76 and 43-44 km/h - and the hairpin G taken with the right
 * wheels on the inner grass.  The computer left the course in the approach
 * to F.  The calibration: video L, game = L - 586.27 s, the speed every
 * second from L 586 to 652 (the annex's 1-per-second list) integrated over
 * the clock; its references are the computer's slowest points in each bend
 * (cf05's trace), raw errors A -86.8, B -24.5, C +22.8, D +76.8, E -85.2 and
 * F +12.3 m, none stretched; the finish 2361.1 m integrated against the
 * run's 2389.8 m.  So each point to C sits on the computer's own slowest
 * point of its bend (or the stretch between them) and holds the human's
 * speed of that bend, braking fully into it.  From C's second low (1290 m)
 * to the S past G a point line (kGoldMarkPointLine) stands for the bends'
 * points: there the course distance runs unevenly (in G, from 2245 to
 * 2265 m, the car travelled 54 m while the course distance moved 20), so a
 * speed or an offset by the metre held the car at G's 40 km/h up the
 * straight before it and its aim cut over G's apex kerb onto the grass
 * (85.885 s with the points, slow against bronze's 72.5).  Scale 0.96 on
 * the points to C: 0.95 finished slower, 0.97 left the course in A.
 * From 26.3 to 1047.6 m the points are the disc's demo (LIA0008, played on the
 * port), in place of the ones there: its speed (divided by the table's scale,
 * so the car aims at the demo's own), offset, gear and brakes, a row every 40 m
 * driven and at each brake or lift; the demo leaves the course at 1246.1 m. */
constexpr GoldPoint kGoldIA8[] = {
    { 26.3f, 174.0f, -0.01f, 4, kGoldMarkNone },
    { 67.7f, 183.9f, -0.68f, 4, kGoldMarkNone },
    { 107.8f, 193.5f, -2.76f, 4, kGoldMarkNone },
    { 150.2f, 202.9f, -4.84f, 5, kGoldMarkNone },
    { 191.4f, 207.7f, -5.83f, 5, kGoldMarkNone },
    { 233.1f, 213.4f, -5.76f, 5, kGoldMarkNone },
    { 275.0f, 217.4f, -3.74f, 5, kGoldMarkNone },
    { 317.5f, 220.0f, -2.19f, 5, kGoldMarkNone },
    { 321.4f, 219.7f, -2.16f, 5, kGoldMarkNone },
    { 325.3f, 218.5f, -2.16f, 5, kGoldMarkBrake },
    { 343.9f, 195.4f, -2.41f, 4, kGoldMarkNone },
    { 354.4f, 190.5f, -2.64f, 4, kGoldMarkNone },
    { 361.3f, 188.6f, -2.76f, 4, kGoldMarkNone },
    { 368.1f, 185.9f, -2.84f, 4, kGoldMarkBrake },
    { 374.9f, 182.0f, -2.90f, 4, kGoldMarkNone },
    { 381.5f, 179.6f, -2.90f, 4, kGoldMarkNone },
    { 424.6f, 182.5f, -1.41f, 4, kGoldMarkNone },
    { 451.7f, 186.7f, 0.32f, 4, kGoldMarkNone },
    { 462.0f, 184.3f, 0.99f, 4, kGoldMarkNone },
    { 482.4f, 185.7f, 2.49f, 4, kGoldMarkNone },
    { 496.0f, 180.9f, 3.91f, 4, kGoldMarkBrake },
    { 499.3f, 179.0f, 4.22f, 4, kGoldMarkNone },
    { 505.8f, 176.7f, 4.79f, 4, kGoldMarkNone },
    { 548.3f, 180.6f, 8.18f, 4, kGoldMarkNone },
    { 588.6f, 186.1f, 9.44f, 4, kGoldMarkNone },
    { 630.1f, 190.6f, 8.32f, 4, kGoldMarkNone },
    { 633.6f, 190.6f, 8.11f, 4, kGoldMarkNone },
    { 637.1f, 189.7f, 7.89f, 4, kGoldMarkBrake },
    { 650.5f, 176.2f, 6.76f, 4, kGoldMarkNone },
    { 656.9f, 173.9f, 6.12f, 4, kGoldMarkBrake },
    { 672.2f, 156.1f, 4.37f, 3, kGoldMarkNone },
    { 680.6f, 151.8f, 3.33f, 3, kGoldMarkNone },
    { 688.9f, 149.0f, 2.39f, 3, kGoldMarkNone },
    { 691.6f, 147.7f, 2.11f, 3, kGoldMarkNone },
    { 732.1f, 151.9f, -0.14f, 3, kGoldMarkNone },
    { 774.0f, 157.3f, 0.01f, 4, kGoldMarkNone },
    { 815.2f, 163.2f, 1.04f, 4, kGoldMarkNone },
    { 818.3f, 162.4f, 1.09f, 4, kGoldMarkNone },
    { 835.8f, 162.1f, 1.27f, 4, kGoldMarkNone },
    { 841.5f, 160.8f, 1.33f, 4, kGoldMarkNone },
    { 853.1f, 160.3f, 1.42f, 4, kGoldMarkNone },
    { 858.8f, 158.9f, 1.47f, 4, kGoldMarkNone },
    { 861.6f, 158.8f, 1.49f, 4, kGoldMarkNone },
    { 869.7f, 156.0f, 1.53f, 4, kGoldMarkNone },
    { 874.9f, 154.3f, 1.55f, 4, kGoldMarkNone },
    { 877.6f, 153.3f, 1.56f, 4, kGoldMarkNone },
    { 880.2f, 152.5f, 1.57f, 3, kGoldMarkNone },
    { 882.9f, 151.7f, 1.58f, 3, kGoldMarkNone },
    { 888.2f, 151.0f, 1.61f, 3, kGoldMarkNone },
    { 890.8f, 150.4f, 1.64f, 3, kGoldMarkNone },
    { 930.9f, 155.1f, 2.79f, 4, kGoldMarkNone },
    { 973.7f, 166.0f, 1.28f, 4, kGoldMarkNone },
    { 1000.6f, 171.6f, -3.92f, 4, kGoldMarkNone },
    { 1006.6f, 170.0f, -4.67f, 4, kGoldMarkBrake },
    { 1021.2f, 156.8f, -5.79f, 4, kGoldMarkNone },
    { 1030.0f, 153.9f, -6.06f, 4, kGoldMarkNone },
    { 1035.8f, 152.6f, -6.08f, 3, kGoldMarkNone },
    { 1038.8f, 152.0f, -6.06f, 3, kGoldMarkNone },
    { 1047.6f, 149.5f, -5.82f, 3, kGoldMarkNone },
    { 1075.0f, 135.0f, 0.0f, 3, kGoldMarkNone }, /* "Curva C, apoio" L 610 (game 23.73) 135: 1097.4 m; C +22.8 m raw */
    { 1200.0f, 138.0f, 0.0f, 3, kGoldMarkNone }, /* L 612 (game 25.73) 138: 1171.7 m (C's pylons 34-36, 1201.75-1221.25
                                                    m, seen at L 611); C +22.8 m raw */
    { 1290.0f, 127.0f, 0.0f, 3, kGoldMarkPointLine }, /* L 614 (game 27.73) 127: 1246.3 m; at the computer's
                                                          second slowest of C, 1290 m; C +22.8 m raw; the point
                                                          line from here (D to the S past G) */
    { 2385.0f, 0.0f, 0.0f, 2, kGoldMarkNone },   /* the point line's end, no speed held: L 650-652
                                                    (game 63.73-65.73) 77-102 2nd-3rd: 2276.0-2325.0 m; F +12.3 m raw */
    { 2400.0f, 100.0f, 0.0f, 3, kGoldMarkNone }, /* L 652 (game 65.73) 102 3rd: 2325.0 m; F +12.3 m raw; past the
                                                    finish (run to 2389.8 m, 2361.1 m integrated), the cap to it */
};

/* A-6, Mid-Field, Jaguar XKR: a right then a long left through a tunnel.
 * The computer braked from 190 to about 138 km/h for the first right, held
 * it and slid out on the left (the outside), off the course at 405.00 m; the
 * human brakes 0.3-0.5 s past the 50 m board from 191 to 111-113 km/h, takes
 * the tunnel's mouth at 118-122 km/h with the right wheels on the inner kerb
 * and the long left at 119-124 km/h.  The calibration: video S, game = S -
 * 7:42.9, the annex's table (S, 1 reading/s, 4/s from 4.0 to 10.6 s)
 * integrated from the flying start; no reference stretched: the computer's
 * peak before the first right +24.7 m raw, its lowest in it (where it left)
 * -74.5 m raw.  The exit of the long left: at the human's 136 km/h from
 * 845.5 m the car ran wide to the right and off the course at 883.45 m, so
 * the exit's 122-125 km/h are held to 850 m (two points with no instant of
 * their own).  The tunnel's mouth kerb allowed.  With the video's speeds,
 * scale 1.01: 28.084 s, bronze (29.5); at 1.00 clean in 28.276 s, at 1.02
 * off the course at 858.02 m.  The speeds up to 675.7 m are now the
 * demo's (the rule above kGoldB3; the comments' km/h stay the video's), at
 * scale 0.98: 28.223 s, bronze; at 1.01 off the course.  The
 * braking point is the test's demo's (data_US/demo/L0A0006 played on the
 * port: its first brake at 251.6 m, 12.0 m before the
 * course's painted red dashes from 263.6 m), on the video's peak (248.9 m)
 * moved there; the course's white dashes 600.6-614.5 and 676.2-697.0 m
 * (their centres) are lifts with no brake, each from 1.1 m
 * before its first dash's centre to 1.1 m past its last's, its points
 * holding the higher speed of the two around them (the caps unchanged);
 * the white at 316.0-320.5 m, 9.5 m past the red's last dash, is the
 * braking's exit the paint shows (red, then white), not a lift. */
constexpr GoldPoint kGoldA6[] = {
    { 26.6f, 168.7f, 0.00f, 3, kGoldMarkNone },
    { 83.66f, 175.9f, 0.47f, 3, kGoldMarkNone },
    { 110.3f, 179.2f, 0.81f, 3, kGoldMarkNone },
    { 150.6f, 183.4f, 1.33f, 3, kGoldMarkNone },
    { 200.19f, 188.0f, 1.96f, 3, kGoldMarkNone },
    { 237.08f, 190.8f, 1.32f, 3, kGoldMarkNone },
    { 251.6f, 191.0f, 0.81f, 3, kGoldMarkBrake }, /* "pico / inicio da frenagem" S 7:48.2 (game 5.00) 191 km/h: 248.9 m
                                                    integrated, the computer's peak +24.7 m raw; at the demo's first
                                                    brake (191.9 km/h) */
    { 287.48f, 149.9f, -0.60f, 3, kGoldMarkNone },
    { 301.52f, 130.4f, 0.16f, 3, kGoldMarkNone },
    { 330.2f, 112.5f, 2.88f, 3, kGoldMarkNone },  /* "minimo da 1a direita" S 7:50.2 (game 7.0) 111: 330.2 m; the
                                                    computer's lowest -74.5 m raw */
    { 343.90f, 113.5f, 3.22f, 3, kGoldMarkNone },
    { 355.1f, 114.3f, 2.81f, 3, kGoldMarkNone },  /* the same, S 7:51.0 (game 7.8) 113: 355.1 m; -74.5 m raw */
    { 361.43f, 114.8f, 2.35f, 3, kGoldMarkNone },
    { 367.7f, 115.4f, 1.75f, 2, kGoldMarkNone },  /* "aceleracao em 2a" S 7:51.4 (game 8.2) 113: 367.7 m; -74.5 m raw */
    { 379.00f, 116.6f, 0.41f, 2, kGoldMarkNone },
    { 406.2f, 119.3f, 0.0f, 2, kGoldMarkNone },  /* the same, S 7:52.6 (game 9.4) 118: 406.2 m; -74.5 m raw */
    { 419.4f, 119.8f, 0.0f, 2, kGoldMarkKerb },  /* "zebra interna da entrada do tunel" S 7:53.0 (game 9.8) 120:
                                                    419.4 m; -74.5 m raw */
    { 446.3f, 120.7f, 0.0f, 3, kGoldMarkNone },  /* the same, S 7:53.8 (game 10.6) 122: 446.3 m; -74.5 m raw */
    { 463.0f, 120.7f, 0.0f, 3, kGoldMarkNone },  /* "dentro do tunel" S 7:54 (game 11.1) 119: 463.0 m; -74.5 m raw */
    { 496.6f, 121.8f, 0.0f, 3, kGoldMarkNone },  /* "placa 50 m da esquerda" S 7:55 (game 12.1) 123: 496.6 m;
                                                    -74.5 m raw */
    { 531.6f, 125.1f, 0.0f, 3, kGoldMarkNone },  /* "esquerda longa (entrada)" S 7:56 (game 13.1) 129: 531.6 m;
                                                    -74.5 m raw */
    { 567.9f, 131.7f, 0.0f, 3, kGoldMarkNone },  /* the same, S 7:57 (game 14.1) 132: 567.9 m; -74.5 m raw */
    { 599.2f, 133.3f, 0.0f, 3, kGoldMarkNone },  /* "esquerda longa (meio)" S 7:58 (game 15.0) 119: 599.2 m;
                                                    -74.5 m raw */
    { 599.5f, 133.2f, 0.0f, 3, kGoldMarkLift },  /* white 600.6-614.5 m */
    { 615.6f, 127.4f, 0.0f, 3, kGoldMarkNone },
    { 675.1f, 123.7f, 0.0f, 3, kGoldMarkLift },  /* white 676.2-697.0 m */
    { 698.1f, 124.0f, 0.0f, 3, kGoldMarkNone },
    { 703.9f, 124.0f, 0.0f, 3, kGoldMarkNone },  /* the same, S 8:01 (game 18.1) 124: 703.9 m; -74.5 m raw */
    { 738.0f, 122.0f, 0.0f, 3, kGoldMarkNone },  /* "saida" S 8:02 (game 19.1) 122: 738.0 m; -74.5 m raw */
    { 800.0f, 122.0f, 0.0f, 3, kGoldMarkNone },  /* between "saida" game 19.1 (122, 738.0 m) and 22.1 (136, 845.5 m):
                                                    the car held off the right edge; -74.5 m raw */
    { 850.0f, 125.0f, 0.0f, 3, kGoldMarkNone },  /* the same stretch, past game 22.1's 845.5 m; -74.5 m raw */
    { 884.6f, 145.0f, 0.0f, 3, kGoldMarkNone },  /* "reta final" S 8:06 (game 23.1) 145: 884.6 m; -74.5 m raw */
    { 1057.9f, 0.0f, 0.0f, 3, kGoldMarkNone },   /* "chegada" S 8:09.8 (game 26.890) ~185: 1057.9 m; no speed held:
                                                    the computer's to the finish; -74.5 m raw */
};

/* S-1, Apricot Hill, VX220, one flying lap: the computer left the course at
 * 2604.92 m, at the apex of the right after the hairpin, on the inside - its
 * racing line put the right wheels past the inner kerb - while the human
 * takes it at 120-125 km/h with the right wheels on that kerb; the cones of
 * the final chicane sit just past the kerbs, the line passing 0.54-4.31 m
 * left of the first leg's (its log's pylon lines).  The calibration: video
 * L, game = the test's clock; the HUD every 2 s (cf08-hud-S-1.tsv, "hud"
 * below) integrated from
 * the flying start and stretched between the start, the chicane's legs
 * (pylons 0-11 +5.8 m, pylons 12-20 -6.9 m stretched) and the lap (3865.4
 * m, -134.2 m raw); the annex's table rows ("table" below) stretched by the
 * lap alone (-158.1 m raw).  From 719.2 m on the human's speeds, the hairpin
 * and the bends around it from the table rows; the aim 2.5 m left through
 * the apex; in the chicane the aim left of the line from 2959.5 m through
 * the first leg (cones on the right) and right of it from 3040.0 m, 17 m
 * before the second, kerb allowed from 2995.0 to 3085.0 m.  In an earlier
 * calibration, at scale 1.00 and with no offset from 2959.5 m to 3065.0 m,
 * the car hit pylon 3 at 3012.65 m.  Scale 1.01: 103.007 s, bronze (104.5).
 * From 25.8 to 682.1 m (frame 1220, where the port's two rounding modes drift
 * 1 m apart) the points are the disc's demo (L0S0001, played on the port):
 * its speed times 1.02 (divided by the table's scale), offset, gear and its
 * brake at 478.1 m, a row every 40 m driven and at each change of pedal. */
constexpr GoldPoint kGoldS1[] = {
    { 25.8f, 131.8f, 0.00f, 3, kGoldMarkNone },
    { 68.1f, 139.3f, 0.00f, 3, kGoldMarkNone },
    { 109.9f, 145.6f, 0.00f, 3, kGoldMarkNone },
    { 150.7f, 150.7f, 0.00f, 3, kGoldMarkNone },
    { 192.6f, 153.7f, 0.00f, 4, kGoldMarkNone },
    { 235.5f, 157.6f, 0.00f, 4, kGoldMarkNone },
    { 276.3f, 160.7f, 0.00f, 4, kGoldMarkNone },
    { 317.9f, 162.3f, 0.48f, 4, kGoldMarkNone },
    { 359.0f, 161.8f, 0.08f, 4, kGoldMarkNone },
    { 400.7f, 161.3f, -0.48f, 4, kGoldMarkNone },
    { 442.8f, 159.9f, -0.77f, 4, kGoldMarkNone },
    { 469.4f, 159.1f, 0.13f, 4, kGoldMarkNone },
    { 478.1f, 156.6f, 0.53f, 4, kGoldMarkBrake },
    { 508.6f, 115.3f, 1.84f, 3, kGoldMarkNone },
    { 517.2f, 111.2f, 1.98f, 3, kGoldMarkNone },
    { 558.6f, 112.0f, 2.04f, 3, kGoldMarkNone },
    { 598.8f, 112.4f, 1.10f, 3, kGoldMarkNone },
    { 638.9f, 113.0f, 1.90f, 3, kGoldMarkNone },
    { 679.9f, 116.6f, 2.96f, 3, kGoldMarkNone },
    { 682.1f, 116.9f, 3.11f, 3, kGoldMarkNone },
    { 719.2f, 123.0f, 0.0f, 3, kGoldMarkNone },  /* hud l2s_01 0:26 (game 18.12) 123 (the 180-degree left): 719.2 m;
                                                    stretched (the lap -134.2 m raw, pylons 0-11 +5.8 m) */
    { 791.6f, 130.0f, 0.0f, 3, kGoldMarkNone },  /* hud l2s_01 0:28 (game 20.10) 130: 791.6 m; the same */
    { 867.7f, 133.0f, 0.0f, 3, kGoldMarkNone },  /* hud l2s_01 0:30 (game 22.10) 133: 867.7 m; the same */
    { 946.1f, 138.0f, 0.0f, 3, kGoldMarkNone },  /* hud l2s_01 0:32 (game 24.10) 138: 946.1 m; the same */
    { 1025.3f, 136.0f, 0.0f, 3, kGoldMarkNone }, /* hud l2s_01 0:34 (game 26.10) 136: 1025.3 m; the same */
    { 1104.2f, 134.0f, 0.0f, 3, kGoldMarkNone }, /* hud l2s_01 0:36 (game 28.12) 134: 1104.2 m; the same */
    { 1181.8f, 137.0f, 0.0f, 3, kGoldMarkNone }, /* hud l2s_01 0:38 (game 30.10) 137: 1181.8 m; the same */
    { 1262.8f, 143.0f, 0.0f, 3, kGoldMarkNone }, /* hud l2s_01 0:40 (game 32.10) 143: 1262.8 m; the same */
    { 1347.6f, 150.0f, 0.0f, 3, kGoldMarkNone }, /* hud l2s_01 0:42 (game 34.10) 150: 1347.6 m; the same */
    { 1434.9f, 152.0f, 0.0f, 4, kGoldMarkNone }, /* hud l2s_01 0:44 (game 36.10) 152, 4th: 1434.9 m; the same */
    { 1521.7f, 148.0f, 0.0f, 4, kGoldMarkNone }, /* hud l2s_01 0:46 (game 38.10) 148: 1521.7 m; the same */
    { 1605.9f, 146.0f, 0.0f, 4, kGoldMarkNone }, /* hud l2s_02 0:48 (game 40.08) 146: 1605.9 m; the same */
    { 1689.8f, 144.0f, 0.0f, 4, kGoldMarkNone }, /* hud l2s_02 0:50 (game 42.08) 144: 1689.8 m; the same */
    { 1774.5f, 146.0f, 0.0f, 4, kGoldMarkNone }, /* hud l2s_02 0:52 (game 44.10) 146: 1774.5 m; the same */
    { 1861.8f, 156.0f, 0.0f, 4, kGoldMarkNone }, /* hud l2s_02 0:54 (game 46.10) 156: 1861.8 m; the same */
    { 1955.0f, 166.0f, 0.0f, 4, kGoldMarkNone }, /* hud l2s_02 0:56 (game 48.10) 166 (the hairpin's straight):
                                                    1955.0 m; the same */
    { 2053.9f, 176.0f, 0.0f, 4, kGoldMarkNone }, /* hud l2s_02 0:58 (game 50.10) 176: 2053.9 m; the same */
    { 2149.8f, 181.0f, 0.0f, 4, kGoldMarkNone }, /* table "frenagem do grampo" game 52.6 181: 2149.8 m stretched (the
                                                    lap -158.1 m raw); the computer's peak before the hairpin -12.6 m
                                                    stretched (hud) */
    { 2193.6f, 121.0f, 0.0f, 3, kGoldMarkNone }, /* the same, game 53.6 121: 2193.6 m; the lap -158.1 m raw */
    { 2223.2f, 84.0f, 0.0f, 2, kGoldMarkNone },  /* the same, game 54.6 84: 2223.2 m; the lap -158.1 m raw */
    { 2246.4f, 76.0f, 0.0f, 2, kGoldMarkNone },  /* table "grampo (direita) apice" game 55.6 76: 2246.4 m; the lap
                                                    -158.1 m raw; the computer's lowest in the hairpin +4.0 m
                                                    stretched (hud) */
    { 2292.8f, 84.0f, 0.0f, 2, kGoldMarkNone },  /* table "saida do grampo" game 57.6 84: 2292.8 m; the lap -158.1 m
                                                    raw */
    { 2373.1f, 101.0f, 0.0f, 2, kGoldMarkNone }, /* the same, game 60.6 101: 2373.1 m; the lap -158.1 m raw */
    { 2411.7f, 104.0f, 0.0f, 3, kGoldMarkNone }, /* table "curva longa a direita, acelerando" game 61.9 104: 2411.7 m;
                                                    the lap -158.1 m raw */
    { 2540.2f, 118.0f, 0.0f, 3, kGoldMarkNone }, /* the same, game 65.9 118: 2540.2 m; the lap -158.1 m raw */
    { 2557.5f, 120.0f, 2.5f, 3, kGoldMarkNone }, /* table "apice da curva a direita" game 66.4 120: 2557.5 m; the lap
                                                    -158.1 m raw; the aim 2.5 m left */
    { 2610.7f, 125.0f, 2.5f, 3, kGoldMarkNone }, /* the same, game 67.9 125: 2610.7 m; the lap -158.1 m raw (where the
                                                    computer left, 2604.92 m: hud game 66.9) */
    { 2629.0f, 127.0f, 0.0f, 3, kGoldMarkNone }, /* table "saida da curva, reta curta" game 68.4 127: 2629.0 m; the
                                                    lap -158.1 m raw */
    { 2706.1f, 139.0f, 0.0f, 3, kGoldMarkNone }, /* the same, game 70.4 139: 2706.1 m; the lap -158.1 m raw */
    { 2810.7f, 149.0f, 0.0f, 3, kGoldMarkNone }, /* table "trecho ate a chicane" game 72.9 149: 2810.7 m; the lap
                                                    -158.1 m raw */
    { 2832.3f, 150.0f, 0.0f, 3, kGoldMarkNone }, /* table "curva a esquerda antes da chicane" game 73.4 150: 2832.3 m;
                                                    the lap -158.1 m raw */
    { 2852.3f, 126.0f, 0.0f, 3, kGoldMarkNone }, /* the same, game 73.9 126: 2852.3 m; the lap -158.1 m raw */
    { 2870.5f, 125.0f, 0.0f, 3, kGoldMarkNone }, /* table "entre a curva e a chicane" game 74.4 125: 2870.5 m; the lap
                                                    -158.1 m raw */
    { 2959.5f, 121.0f, 1.5f, 3, kGoldMarkNone }, /* the same, game 76.9 121: 2959.5 m; the lap -158.1 m raw; the aim
                                                    1.5 m left (the first leg's cones on the right) */
    { 2977.0f, 120.0f, 2.0f, 3, kGoldMarkNone }, /* table "chicane de cones" game 77.4 120: 2977.0 m; the lap -158.1 m
                                                    raw; the aim 2.0 m left */
    { 2995.0f, 120.0f, 1.5f, 3, kGoldMarkKerb }, /* table "chicane, perna direita (cones a direita)" game 77.4-78.4
                                                    120-119: pylons 0-11 at 3002.00-3038.25 m (+5.8 m stretched);
                                                    7 m before pylon 0, the aim 1.5 m left */
    { 3020.0f, 119.0f, 1.5f, 3, kGoldMarkKerb }, /* the same leg, 119, 2 m before pylon 6 (3022.00 m); +5.8 m
                                                    stretched */
    { 3040.0f, 116.0f, -2.5f, 3, kGoldMarkKerb }, /* table "chicane, perna esquerda (cones a esquerda)" game 78.9-79.4
                                                     120-116: pylons 12-20 at 3056.75-3080.25 m (-6.9 m stretched);
                                                     17 m before pylon 12, the aim 2.5 m right */
    { 3065.0f, 109.0f, -2.0f, 3, kGoldMarkKerb }, /* table "saida da chicane (minimo)" game 80.4-80.9 109 (3078.6-3094.4
                                                     m, the lap -158.1 m raw), from pylon 15 (3064.50 m; -6.9 m
                                                     stretched); the aim 2.0 m right */
    { 3085.0f, 109.0f, 0.0f, 3, kGoldMarkNone }, /* the same, past pylon 20 (3080.25 m); -6.9 m stretched */
    { 3162.7f, 114.0f, 0.0f, 3, kGoldMarkNone }, /* hud l2s_02 1:30 (game 82.14) 114: 3162.7 m; the lap -134.2 m raw,
                                                    pylons 12-20 -6.9 m stretched */
    { 3226.9f, 120.0f, 0.0f, 3, kGoldMarkNone }, /* hud l2s_02 1:32 (game 84.10) 120: 3226.9 m; the same */
    { 3298.2f, 127.0f, 0.0f, 3, kGoldMarkNone }, /* hud l2s_02 1:34 (game 86.16) 127: 3298.2 m; the same */
    { 3368.1f, 0.0f, 0.0f, 3, kGoldMarkNone },   /* hud l2s_03 1:36 (game 88.10) 130: 3368.1 m; the same; no speed
                                                    held: the computer's to the finish */
};

/* IA-4, Tokyo R246, Castrol Mugen NSX: a straight to a braked right, then
 * an S taken over its kerbs.  The computer braked from 248 km/h at 781 m
 * down to 116 km/h by 880 m, then ran wide out of the right with the guard
 * braking (85 km/h at 1000 m), 35.715 s, slow (bronze 34.4).  The human
 * brakes past the 100 m board from 249-252 to 117-122 km/h, leaves the
 * right wide over the left kerb (123 to 173 km/h), and lifts once before the
 * S (198 to 163 km/h in 4th) to cross it over the kerbs.  The calibration:
 * video L, game = L - 268.44 s, the annex's table integrated from the
 * flying start (155 km/h held to game 0.6) and stretched to the finish, the
 * only reference: 1668.6 m integrated, 1690.3 m measured, -21.6 m raw
 * (-1.28 %), so no stretched error; against this table's run the car's
 * lowest in the right came at 945.21 m (117.6 km/h), +17 to +24 m past the
 * human's 921.5-928.3 m.  The table starts at the end of the straight (the
 * computer is at full throttle before it) and leaves the last stretch to
 * the finish at the human's speeds.  The braking starts at the human's
 * braking points (kGoldMarkBrake), the right's at "Inicio da freada" and
 * the S's at its last instant without the brake, the peak (1310.7 m).
 * At the human's 165 and 163 km/h at the S's entry the car collided at
 * 1392.00 m, at 160 and 157 at 1393.24 m, at 155 and 150 at 1395.08 m, at
 * 150 and 145 at 1431.77 m, at 145 and 140 at 1437.22 m; at 135 and 130
 * it finished in 34.451 s (slow): the entry is held at 140 and 135.
 * Braking from the S's "Freada curta" (1323.9 m) instead of the peak, the
 * car collided at 1390.60 m with the entry at 155 and 150 and at 1390.19 m
 * with it at 140 and 135.  These entry and braking probes ran at the
 * chosen scale, 1.02.  The right's exit and the S kerb allowed.  At
 * 1.01 times the table's speeds the car finished in 34.253 s, at 1.02 in
 * 34.223 s, at 1.03 in 34.261 s: scale 1.02, clean with both scales 0.01
 * away from it clean and slower, bronze. */
constexpr GoldPoint kGoldIA4[] = {
    { 819.6f, 249.0f, 0.0f, 5, kGoldMarkNone },  /* "Fim da reta" L 283.0 (game 14.56) 249 km/h, the 100 m board:
                                                    819.6 m stretched (809.1 m integrated); the finish -21.6 m
                                                    raw */
    { 829.1f, 230.0f, 0.0f, 4, kGoldMarkBrake }, /* "Inicio da freada" L 283.14 (game 14.70) 230: 829.1 m; the
                                                    finish -21.6 m raw; the human's braking point */
    { 865.0f, 189.0f, 0.0f, 4, kGoldMarkNone },  /* "Placa de 50 m" L 283.75 (game 15.30) 189, 4th to 3rd: 865.0 m;
                                                    the finish -21.6 m raw */
    { 921.5f, 120.0f, 0.0f, 3, kGoldMarkNone },  /* "Minimo da 1a curva" L 285.0 (game 16.60) 120: 921.5 m; the
                                                    finish -21.6 m raw, the car's lowest +23.7 m */
    { 928.3f, 122.0f, 0.0f, 3, kGoldMarkNone },  /* the same, L 285.25 (game 16.80) 122: 928.3 m; the finish -21.6 m
                                                    raw, the car's lowest +16.9 m */
    { 937.3f, 123.0f, 0.0f, 3, kGoldMarkKerb },  /* "Saida" L 285.5 (game 17.06) 123, wide over the left kerb:
                                                    937.3 m; the finish -21.6 m raw */
    { 950.9f, 135.0f, 0.0f, 3, kGoldMarkKerb },  /* the same, game 17.435 135: 950.9 m; the finish -21.6 m raw */
    { 966.0f, 151.0f, 0.0f, 4, kGoldMarkKerb },  /* the same, game 17.81 151: 966.0 m; the finish -21.6 m raw */
    { 982.5f, 161.0f, 0.0f, 4, kGoldMarkKerb },  /* the same, game 18.185 161 in 4th: 982.5 m; the finish -21.6 m
                                                    raw */
    { 1000.1f, 173.0f, 0.0f, 4, kGoldMarkKerb }, /* the same, L 287.0 (game 18.56) 173: 1000.1 m; the finish -21.6 m
                                                    raw; kerb allowed from here to T1, the human's wide
                                                    exit */
    { 1147.3f, 183.0f, 0.0f, 4, kGoldMarkNone }, /* "T1" L ~290 (game 21.5) 183: 1147.3 m; the finish -21.6 m raw */
    { 1242.3f, 190.0f, 0.0f, 4, kGoldMarkNone }, /* "Aproximacao do S" L 291.75 (game 23.31) 190, the 100 m board:
                                                    1242.3 m; the finish -21.6 m raw */
    { 1296.8f, 197.0f, 0.0f, 4, kGoldMarkNone }, /* the same, L 292.75 (game 24.31) 197, the 50 m board: 1296.8 m;
                                                    the finish -21.6 m raw */
    { 1310.7f, 198.0f, 0.0f, 4, kGoldMarkBrake }, /* "Pico antes do S" L 293.0 (game 24.56) 198: 1310.7 m; the
                                                     finish -21.6 m raw; the human's braking point (the last
                                                     instant without the brake) */
    { 1323.9f, 179.0f, 0.0f, 4, kGoldMarkNone }, /* "Freada curta" L 293.25 (game 24.81) 179: 1323.9 m; the finish
                                                    -21.6 m raw */
    { 1336.0f, 140.0f, 0.0f, 4, kGoldMarkKerb }, /* the same, L 293.5 (game 25.06) 165, held at 140: 1336.0 m; the
                                                    finish -21.6 m raw */
    { 1347.6f, 135.0f, 0.0f, 4, kGoldMarkKerb }, /* the same, L 293.75 (game 25.31) 163, held at 135; "S (dir/esq)"
                                                    over the kerbs from there: 1347.6 m; the finish -21.6 m raw */
    { 1479.1f, 172.0f, 0.0f, 4, kGoldMarkNone }, /* "S (dir/esq)" L 296.5 (game 28.1) 172: 1479.1 m; the finish
                                                    -21.6 m raw */
    { 1690.0f, 200.0f, 0.0f, 4, kGoldMarkNone }, /* "Chegada" L 300.57 (game 32.13) 200: 1690.0 m, the finish
                                                    (1690.3 m measured), -21.6 m raw */
};

/* B-1, the New Beetle 2.0's straight with the stop in the box: the gold
 * runs start with the manual box ("start in second gear", T 0:21), the
 * fastest one (Y, 34.096 s) in 2nd at the 100 m gantry and in 3rd at the
 * 200 m one.  The table holds no speed (the computer's, and the stop in
 * the box, as without the gold path); it marks the manual box from the start up to
 * the 200 m gantry: the launch and the 1-2 and 2-3 shifts.  The run starts
 * at 10340.25 m, before the line (the lap 10342.2 m), hence the last two
 * points.  The calibration: video Y, game = Y - 6.38 s, the finish
 * (1011.1 m) -9.2 m raw. */
constexpr GoldPoint kGoldB1[] = {
    { 0.0f, 0.0f, 0.0f, 2, kGoldMarkManualBox }, /* the line START, game 0.00: 0.0 m; the finish -9.2 m raw */
    { 200.0f, 0.0f, 0.0f, 3, kGoldMarkNone },    /* "200 m" Y 0:17 (game 10.62) 98, 3rd: 200.0 m, the 200M gantry,
                                                    -29.0 m raw, +4.7 m stretched */
    { 10340.0f, 0.0f, 0.0f, 2, kGoldMarkManualBox }, /* the start, before the line: 10340.0 m (the run from
                                                        10340.25 m); the finish -9.2 m raw */
    { 10342.5f, 0.0f, 0.0f, 2, kGoldMarkNone },  /* past the lap's end (10342.2 m): 10342.5 m; the finish -9.2 m raw */
};

/* A-3, Mid-Field's first fast right, Honda S2000, from a standing start:
 * the human at full throttle to 172 km/h just past the 50 m board, a short
 * braking to 128 with the shift to 3rd, then the long right at a steady
 * 125-130.  The calibration (video S, game time "t"): the annex's table
 * integrated from the standing start and stretched to the finish, the
 * only reference: 966.7 m integrated, 1025.6 m measured, -58.9 m raw; the
 * metres here are the stretched ones less the 1.8 m the run starts before
 * the line (from 3595.3 m, the lap 3597.1 m).  The braking starts at the
 * human's braking point (kGoldMarkBrake), the peak, the annex's last
 * instant without the brake.  At 1.01 times the table's speeds the car
 * finished in 30.966 s, at 1.02 in 30.944 s, at 1.03 in 30.949 s: scale
 * 1.02, clean with both scales 0.01 away from it clean and slower,
 * bronze.  The braking point is the test's demo's (data_US/demo/L0A0003
 * played on the port: its first brake at 586.0 m, 8.1 m before the
 * course's painted red dashes from 594.1 m), not the video's peak at
 * 575.1 m ("pico, ultimo instante sem frear" S 3:32.7, t 18.58, 172 km/h),
 * whose point it takes the place of.  Up to it the speeds are the demo's
 * (the rule above kGoldB3), the rows from 38.3 m: 30.769 s at 1.02. */
constexpr GoldPoint kGoldA3[] = {
    { 38.3f, 70.5f, 0.00f, 2, kGoldMarkNone },
    { 78.4f, 90.7f, 0.00f, 2, kGoldMarkNone },
    { 118.7f, 106.2f, 0.00f, 2, kGoldMarkNone },
    { 159.8f, 114.0f, 0.00f, 3, kGoldMarkNone },
    { 201.7f, 123.7f, 0.00f, 3, kGoldMarkNone },
    { 241.9f, 132.2f, 0.00f, 3, kGoldMarkNone },
    { 282.2f, 139.7f, 0.00f, 3, kGoldMarkNone },
    { 324.7f, 146.7f, 0.00f, 3, kGoldMarkNone },
    { 366.3f, 152.1f, 0.00f, 3, kGoldMarkNone },
    { 406.3f, 156.5f, 0.00f, 4, kGoldMarkNone },
    { 447.1f, 159.6f, 0.00f, 4, kGoldMarkNone },
    { 489.1f, 164.4f, 0.00f, 4, kGoldMarkNone },
    { 513.76f, 166.9f, 0.46f, 4, kGoldMarkNone },
    { 551.29f, 170.1f, 1.28f, 4, kGoldMarkNone },
    { 574.99f, 171.5f, 1.27f, 4, kGoldMarkNone },
    { 586.0f, 0.0f, 0.85f, 4, kGoldMarkBrake },   /* the demo's first brake (171.3 km/h, 4th); no speed held */
    { 589.37f, 0.0f, 0.65f, 4, kGoldMarkNone },
    { 590.7f, 160.0f, 0.55f, 3, kGoldMarkNone },  /* "frenagem" S 3:33.3 (t 18.90) 160: 592.5 m; the finish -58.9 m
                                                    raw */
    { 607.4f, 138.0f, -1.09f, 3, kGoldMarkNone },  /* S 3:33.7 (t 19.28) 138: 609.2 m; the finish -58.9 m raw */
    { 611.26f, 138.0f, -1.41f, 3, kGoldMarkNone },
    { 619.2f, 128.0f, -1.74f, 3, kGoldMarkNone },  /* S 3:34.0 (t 19.58) 128: 621.0 m; the finish -58.9 m raw */
    { 621.01f, 128.0f, -1.78f, 3, kGoldMarkNone },
    { 642.3f, 125.0f, -1.26f, 3, kGoldMarkNone },  /* "minimo (meio da curva)" S 3:34.7 (t 20.2) 125: 644.1 m; the
                                                    finish -58.9 m raw */
    { 679.96f, 126.0f, 0.03f, 3, kGoldMarkNone },
    { 716.3f, 126.0f, 0.0f, 3, kGoldMarkNone },  /* the same, S 3:36.7 (t 22.2) 126: 718.1 m; the finish -58.9 m raw */
    { 780.1f, 129.0f, 0.0f, 3, kGoldMarkNone },  /* "saida" S 3:38 (t 23.9) 129: 781.9 m; the finish -58.9 m raw */
    { 900.4f, 0.0f, 0.0f, 3, kGoldMarkNone },    /* S 3:41 (t 26.9) 143: 902.2 m; no speed held: the computer's to
                                                    the finish, -58.9 m raw */
};

/* A-2, Laguna Seca's Andretti hairpin (a left), Skyline GT-R V-spec II, from
 * a standing start: the human at full throttle past the pit wall to 175
 * km/h, brakes to 85 at the corner's entry and 73 at the apex.  The
 * calibration (video S, game time "t" on the HUD clock, t = S - 118.70 s):
 * the annex's table integrated from the standing start and stretched
 * between the start, the pit wall's cone at pylon 45 (t 16.698, 561.00 m on
 * the racing line) and the finish (844.0 m), the cone at pylon 44 (t
 * 17.132) +2.6 m off; the metres here are the stretched ones less the
 * 2.1 m the run starts before the line (from 3601.41 m, the lap 3603.5 m).
 * Braking at the human's braking point over line 6 at these speeds: off the
 * course nowhere, 26.739 s (bronze); with the braking point 14.6 m later
 * (579.9 m, the finish-only calibration's) the car left the course in the
 * hairpin.  The hairpin's kerbs allowed.  The braking point is the test's
 * demo's (data_US/demo/L0A0002 played on the port: its first brake at
 * 557.5 m, 7.4 m before the course's painted red dashes from 564.9 m),
 * not the video's 565.3 m. */
constexpr GoldPoint kGoldA2[] = {
    { 482.62f, 0.0f, 0.01f, 4, kGoldMarkNone },
    { 496.93f, 0.0f, -1.83f, 4, kGoldMarkNone },
    { 511.86f, 0.0f, -3.22f, 4, kGoldMarkNone },
    { 535.94f, 0.0f, -4.23f, 4, kGoldMarkNone },
    { 550.47f, 0.0f, -3.83f, 4, kGoldMarkNone },
    { 557.5f, 0.0f, -3.41f, 4, kGoldMarkBrake },   /* the demo's first brake (175.7 km/h, 4th); no speed held */
    { 565.3f, 171.0f, -2.78f, 4, kGoldMarkNone },  /* "frenagem (inicio)" (t 16.78) 171: 567.4 m stretched; the
                                                    video's braking point; the cone at pylon 44 +2.6 m stretched */
    { 569.49f, 171.0f, -2.38f, 4, kGoldMarkNone },
    { 576.4f, 157.0f, -1.62f, 3, kGoldMarkNone },  /* t 17.00 157: 578.5 m; the cone at pylon 44 +2.6 m stretched */
    { 582.22f, 157.0f, -0.90f, 3, kGoldMarkNone },
    { 589.2f, 140.0f, 0.18f, 3, kGoldMarkNone },  /* t 17.28 140: 591.3 m; the cone at pylon 44 +2.6 m stretched */
    { 598.2f, 127.0f, 1.79f, 3, kGoldMarkNone },  /* t 17.50 127: 600.3 m; the cone at pylon 44 +2.6 m stretched */
    { 600.96f, 127.0f, 2.18f, 3, kGoldMarkNone },
    { 605.29f, 127.0f, 2.51f, 3, kGoldMarkNone },
    { 608.4f, 110.0f, 2.56f, 3, kGoldMarkNone },  /* t 17.78 110: 610.5 m; the cone at pylon 44 +2.6 m stretched */
    { 615.4f, 97.0f, 2.36f, 2, kGoldMarkNone },   /* t 18.00 97: 617.5 m; the cone at pylon 44 +2.6 m stretched */
    { 619.12f, 97.0f, 2.07f, 2, kGoldMarkNone },
    { 629.3f, 85.0f, 0.78f, 2, kGoldMarkKerb },   /* "entrada da curva" (t 18.50) 85: 631.4 m; the cone at pylon 44
                                                    +2.6 m stretched */
    { 654.00f, 85.0f, -2.69f, 2, kGoldMarkKerb },
    { 660.4f, 73.0f, -3.25f, 2, kGoldMarkKerb },   /* "minimo (apice)" (t 19.78) 73: 662.5 m; the cone at pylon 44
                                                    +2.6 m stretched */
    { 669.83f, 82.0f, -3.66f, 2, kGoldMarkKerb },
    { 684.2f, 82.0f, -3.32f, 2, kGoldMarkNone },   /* "saida" (t 20.78) 82: 686.3 m; the cone at pylon 44 +2.6 m
                                                    stretched */
    { 686.13f, 95.0f, -3.24f, 2, kGoldMarkNone },
    { 724.96f, 95.0f, -0.93f, 2, kGoldMarkNone },
    { 738.6f, 95.0f, 0.0f, 2, kGoldMarkNone },   /* t 22.78 95: 740.7 m; the cone at pylon 44 +2.6 m stretched */
    { 841.9f, 0.0f, 0.0f, 3, kGoldMarkNone },    /* "chegada" (t 25.894): 844.0 m, the finish; no speed held; the
                                                    cone at pylon 44 +2.6 m stretched */
};

/* IA-5, Laguna Seca's Corkscrew, Dodge Viper GTS, from a flying start: the
 * human brakes from 174 km/h, 7.5 m past the "3" board, to 85 at the
 * Corkscrew's crest (a left) and takes its descent (the right) from 86 up
 * to 108.  The calibration (video L, game time on the HUD clock, L -
 * 349.70 s): the annex's table integrated from the flying start and
 * stretched between the start, the "3" board (pylon 8, 375.5 m from the
 * start, game 8.151) and the finish (958.4 m), the "2" board (pylon 9,
 * game 8.917) +1.4 m off; the metres here are the stretched ones plus the
 * 0.3 m the run starts past the line (from 0.28 m).  Braking at the human's
 * braking point over line 6, at the human's speeds the car left the course
 * at 522.48 m, on the descent's exit; at 0.9 times them it finished in
 * 25.022 s (slow), at 0.88 in 24.885 s, at 0.87 in 24.873 s, at 0.86 in
 * 24.869 s, at 0.85 in 24.894 s, at 0.83 in 24.960 s, at 0.8 in 25.175 s
 * (slow): scale 0.86, clean with both scales 0.01 away from it clean and
 * slower, bronze.  The crest and the descent's kerbs allowed. */
constexpr GoldPoint kGoldIA5[] = {
    { 383.3f, 174.0f, 0.0f, 3, kGoldMarkBrake }, /* "Inicio da freada" (game 8.300) 174: 383.0 m stretched; the
                                                    human's braking point; the "2" board +1.4 m stretched */
    { 395.5f, 167.0f, 0.0f, 3, kGoldMarkNone },  /* "Reducao" (game 8.55) 167: 395.2 m; the "2" board +1.4 m
                                                    stretched */
    { 407.1f, 154.0f, 0.0f, 3, kGoldMarkNone },  /* the same (game 8.80) 154: 406.8 m; the "2" board +1.4 m stretched */
    { 417.7f, 141.0f, 0.0f, 3, kGoldMarkNone },  /* the same (game 9.05) 141: 417.4 m; the "2" board +1.4 m stretched */
    { 427.4f, 129.0f, 0.0f, 3, kGoldMarkNone },  /* the same (game 9.30) 129: 427.1 m; the "2" board +1.4 m stretched */
    { 436.3f, 117.0f, 0.0f, 3, kGoldMarkNone },  /* the same (game 9.55) 117: 436.0 m; the "2" board +1.4 m stretched */
    { 444.3f, 105.0f, 0.0f, 2, kGoldMarkNone },  /* the same (game 9.80) 105: 444.0 m; the "2" board +1.4 m stretched */
    { 451.5f, 95.0f, 0.0f, 2, kGoldMarkNone },   /* the same (game 10.05) 95: 451.2 m; the "2" board +1.4 m stretched */
    { 458.1f, 88.0f, 0.0f, 2, kGoldMarkNone },   /* the same (game 10.30) 88: 457.8 m; the "2" board +1.4 m stretched */
    { 464.3f, 85.0f, 0.0f, 2, kGoldMarkKerb },   /* "Minimo (crista do Corkscrew, esquerda)" (game 10.55) 85:
                                                    464.0 m; the "2" board +1.4 m stretched */
    { 470.5f, 86.0f, 0.0f, 2, kGoldMarkKerb },   /* "Descida (parte direita)" (game 10.80) 86: 470.2 m; the "2" board
                                                    +1.4 m stretched */
    { 475.8f, 87.0f, 0.0f, 2, kGoldMarkKerb },   /* the same (game 11.014) 87: 475.5 m; the "2" board +1.4 m
                                                    stretched */
    { 481.2f, 87.0f, 0.0f, 2, kGoldMarkKerb },   /* the same (game 11.229) 87: 480.9 m; the "2" board +1.4 m
                                                    stretched */
    { 486.7f, 90.0f, 0.0f, 2, kGoldMarkKerb },   /* the same (game 11.443) 90: 486.4 m; the "2" board +1.4 m
                                                    stretched */
    { 492.3f, 93.0f, 0.0f, 2, kGoldMarkKerb },   /* the same (game 11.657) 93: 492.0 m; the "2" board +1.4 m
                                                    stretched */
    { 498.2f, 97.0f, 0.0f, 2, kGoldMarkKerb },   /* the same (game 11.871) 97: 497.9 m; the "2" board +1.4 m
                                                    stretched */
    { 504.3f, 103.0f, 0.0f, 2, kGoldMarkKerb },  /* the same (game 12.086) 103: 504.0 m; the "2" board +1.4 m
                                                    stretched */
    { 510.9f, 108.0f, 0.0f, 2, kGoldMarkNone },  /* the same (game 12.300) 108: 510.6 m; the "2" board +1.4 m
                                                    stretched */
    { 542.4f, 111.0f, 0.0f, 3, kGoldMarkNone },  /* "Saida e Rainey" (game 13.30) 111: 542.1 m; the "2" board +1.4 m
                                                    stretched */
    { 562.4f, 120.0f, 0.0f, 3, kGoldMarkNone },  /* the same (game 13.90) 120: 562.1 m; the "2" board +1.4 m
                                                    stretched */
    { 584.2f, 133.0f, 0.0f, 3, kGoldMarkNone },  /* the same (game 14.50) 133: 583.9 m; the "2" board +1.4 m
                                                    stretched */
    { 608.4f, 146.0f, 0.0f, 3, kGoldMarkNone },  /* the same (game 15.10) 146: 608.1 m; the "2" board +1.4 m
                                                    stretched */
    { 633.2f, 142.0f, 0.0f, 3, kGoldMarkNone },  /* the same (game 15.70) 142: 632.9 m; the "2" board +1.4 m
                                                    stretched */
    { 658.1f, 145.0f, 0.0f, 3, kGoldMarkNone },  /* the same (game 16.30) 145: 657.8 m; the "2" board +1.4 m
                                                    stretched */
    { 958.7f, 0.0f, 0.0f, 4, kGoldMarkNone },    /* "Chegada": 958.4 m, the finish; no speed held; the "2" board
                                                    +1.4 m stretched */
};

/* IA-1, Tokyo R246, Lancer Evolution VI Rally Car, from a flying start: the
 * annex holds the human's speeds from L 0:36 as a list, with only the START
 * (L 0:40) and the finish (39.474 s) to fix them in time; integrated and
 * stretched to the finish they are -167.4 m off it raw, too far to place a
 * braking point.  The table holds no speed: the computer's own line and
 * braking, with the kerbs allowed (kGoldMarkKerb) from 30 m before to 10 m
 * after each stretch where, without the table, the guard braked for a kerb
 * ahead (146-191 m, 818-911 m, 1089-1097 m, 1399 m, 1583-1629 m and
 * 1772-1986 m, the run from 0.18 m). */
constexpr GoldPoint kGoldIA1[] = {
    { 116.0f, 0.0f, 0.0f, 0, kGoldMarkKerb },   /* the guard's kerb braking at 146-191 m, 30 m before */
    { 201.0f, 0.0f, 0.0f, 0, kGoldMarkNone },   /* 10 m after it */
    { 788.4f, 0.0f, 0.0f, 0, kGoldMarkKerb },   /* the same at 818-911 m, 30 m before */
    { 921.0f, 0.0f, 0.0f, 0, kGoldMarkNone },   /* 10 m after it */
    { 1059.1f, 0.0f, 0.0f, 0, kGoldMarkKerb },  /* the same at 1089-1097 m, 30 m before */
    { 1107.2f, 0.0f, 0.0f, 0, kGoldMarkNone },  /* 10 m after it */
    { 1369.0f, 0.0f, 0.0f, 0, kGoldMarkKerb },  /* the same at 1399 m, 30 m before */
    { 1409.0f, 0.0f, 0.0f, 0, kGoldMarkNone },  /* 10 m after it */
    { 1552.5f, 0.0f, 0.0f, 0, kGoldMarkKerb },  /* the same at 1583-1629 m, 30 m before */
    { 1639.3f, 0.0f, 0.0f, 0, kGoldMarkNone },  /* 10 m after it */
    { 1742.2f, 0.0f, 0.0f, 0, kGoldMarkKerb },  /* the same at 1772-1986 m, 30 m before */
    { 1996.0f, 0.0f, 0.0f, 0, kGoldMarkNone },  /* 10 m after it, before the finish (1998.8 m) */
};

/* A-4, the 60 m circle clockwise, RX-7, three laps from a standing start:
 * the human in 3rd at 97-110 km/h, typically 101-106, with the inner wheels
 * on the inner kerb (the annex's table, video S 4:40-5:12; its target
 * ~102-106), 106 at the finish.  The inner pylons stand on the right,
 * 10.2-12.2 m off the racing line, the road's inner edge 9.5-11.5 m off it.
 * The annex's speeds integrated over the three laps (3 x 456.5 m on the
 * racing line) are -344.4 m off raw: the human's lap (13.36 s at ~102
 * km/h, ~377 m by the annex's own count) is a tighter circle than the
 * racing line's.  The table therefore holds an offset, not metres: 106
 * km/h, the finish's, 10 m to the right of the racing line all round, the
 * kerbs allowed. */
constexpr GoldPoint kGoldA4[] = {
    { 5.0f, 106.0f, -10.0f, 3, kGoldMarkKerb },   /* "chegada" S 5:14.7 (t 43.007) 106, 10 m right of the line */
    { 450.0f, 106.0f, -10.0f, 3, kGoldMarkKerb }, /* the same to the lap's end (456.5 m) */
};

/* A-5, the 100 m circle clockwise, RX-7, three laps from a standing start:
 * the human in 3rd at 128-140 km/h, typically 130-138, the inner wheels on
 * the inner kerb (the annex's table, video S 6:15-6:54; its target
 * ~132-136 in 3rd).  The inner pylons stand on the right.  The annex's
 * speeds integrated over the three laps (3 x 758.4 m on the racing line)
 * are -375.6 m off raw, the human on a tighter circle (~628 m a lap by the
 * annex's own count).  The table holds 136 km/h, the target's top, on a
 * circle 1.5 m inside the road's inner edge at each inner pylon; without
 * the table the car left the course. */
constexpr GoldPoint kGoldA5[] = {
    { 0.50f, 136.0f, -7.75f, 3, kGoldMarkNone },    /* the lap's start: pylon 39's offset */
    { 15.75f, 136.0f, -7.75f, 3, kGoldMarkNone },   /* pylon 39 (off -10.21 m): the road's edge -9.25 m +1.50 */
    { 42.75f, 136.0f, -8.50f, 3, kGoldMarkNone },   /* pylon 38 (off -11.09 m): the road's edge -10.00 m +1.50 */
    { 70.00f, 136.0f, -9.50f, 3, kGoldMarkNone },   /* pylon 37 (off -12.13 m): the road's edge -11.00 m +1.50 */
    { 97.50f, 136.0f, -10.50f, 3, kGoldMarkNone },  /* pylon 36 (off -12.97 m): the road's edge -12.00 m +1.50 */
    { 125.25f, 136.0f, -11.00f, 3, kGoldMarkNone }, /* pylon 35 (off -13.57 m): the road's edge -12.50 m +1.50 */
    { 153.00f, 136.0f, -11.25f, 3, kGoldMarkNone }, /* pylon 34 (off -13.92 m): the road's edge -12.75 m +1.50 */
    { 181.00f, 136.0f, -11.50f, 3, kGoldMarkNone }, /* pylon 33 (off -13.97 m): the road's edge -13.00 m +1.50 */
    { 208.75f, 136.0f, -11.25f, 3, kGoldMarkNone }, /* pylon 32 (off -13.74 m): the road's edge -12.75 m +1.50 */
    { 236.75f, 136.0f, -10.50f, 3, kGoldMarkNone }, /* pylon 31 (off -13.24 m): the road's edge -12.00 m +1.50 */
    { 260.00f, 136.0f, -10.00f, 3, kGoldMarkNone }, /* pylon 30 (off -12.65 m): the road's edge -11.50 m +1.50 */
    { 283.25f, 136.0f, -9.50f, 3, kGoldMarkNone },  /* pylon 29 (off -12.04 m): the road's edge -11.00 m +1.50 */
    { 306.25f, 136.0f, -9.00f, 3, kGoldMarkNone },  /* pylon 28 (off -11.48 m): the road's edge -10.50 m +1.50 */
    { 329.25f, 136.0f, -8.50f, 3, kGoldMarkNone },  /* pylon 27 (off -10.99 m): the road's edge -10.00 m +1.50 */
    { 352.25f, 136.0f, -8.00f, 3, kGoldMarkNone },  /* pylon 26 (off -10.58 m): the road's edge -9.50 m +1.50 */
    { 375.00f, 136.0f, -7.75f, 3, kGoldMarkNone },  /* pylon 25 (off -10.28 m): the road's edge -9.25 m +1.50 */
    { 397.75f, 136.0f, -7.50f, 3, kGoldMarkNone },  /* pylon 24 (off -10.09 m): the road's edge -9.00 m +1.50 */
    { 420.50f, 136.0f, -7.50f, 3, kGoldMarkNone },  /* pylon 23 (off -9.96 m): the road's edge -9.00 m +1.50 */
    { 443.25f, 136.0f, -7.50f, 3, kGoldMarkNone },  /* pylon 22 (off -9.99 m): the road's edge -9.00 m +1.50 */
    { 466.25f, 136.0f, -7.50f, 3, kGoldMarkNone },  /* pylon 21 (off -10.13 m): the road's edge -9.00 m +1.50 */
    { 489.25f, 136.0f, -7.75f, 3, kGoldMarkNone },  /* pylon 20 (off -10.37 m): the road's edge -9.25 m +1.50 */
    { 512.25f, 136.0f, -8.25f, 3, kGoldMarkNone },  /* pylon 19 (off -10.71 m): the road's edge -9.75 m +1.50 */
    { 535.25f, 136.0f, -8.50f, 3, kGoldMarkNone },  /* pylon 18 (off -11.13 m): the road's edge -10.00 m +1.50 */
    { 558.50f, 136.0f, -9.00f, 3, kGoldMarkNone },  /* pylon 17 (off -11.60 m): the road's edge -10.50 m +1.50 */
    { 581.50f, 136.0f, -9.50f, 3, kGoldMarkNone },  /* pylon 16 (off -12.04 m): the road's edge -11.00 m +1.50 */
    { 604.75f, 136.0f, -9.50f, 3, kGoldMarkNone },  /* pylon 15 (off -12.14 m): the road's edge -11.00 m +1.50 */
    { 628.00f, 136.0f, -9.50f, 3, kGoldMarkNone },  /* pylon 14 (off -11.96 m): the road's edge -11.00 m +1.50 */
    { 651.25f, 136.0f, -9.00f, 3, kGoldMarkNone },  /* pylon 13 (off -11.51 m): the road's edge -10.50 m +1.50 */
    { 678.25f, 136.0f, -8.25f, 3, kGoldMarkNone },  /* pylon 12 (off -10.94 m): the road's edge -9.75 m +1.50 */
    { 710.25f, 136.0f, -8.00f, 3, kGoldMarkNone },  /* pylon 11 (off -10.41 m): the road's edge -9.50 m +1.50 */
    { 742.25f, 136.0f, -7.75f, 3, kGoldMarkNone },  /* pylon 10 (off -9.77 m): the road's edge -9.25 m +1.50 */
    { 757.40f, 136.0f, -7.75f, 3, kGoldMarkNone },  /* the lap's end (758.4 m less 1 m): pylon 10's offset */
};

/* IB-1, the wet 60 m circle clockwise, Corvette Z06, three laps from a
 * standing start: the annex quotes the human's mean, 86 km/h over 21
 * samples (video Y 20:11 to 20:51, 2nd gear; video X, 92 km/h in 3rd; its
 * target 86-92).  Held over the three laps (3 x 456.5 m on the racing
 * line) the mean is -290.4 m off raw, the human on a tighter circle (a
 * 57-61 m radius by the annex's own count).  The table holds 90 km/h on a
 * circle 0.5 m inside the road's inner edge at each inner pylon (on the
 * right), the kerbs allowed. */
constexpr GoldPoint kGoldIB1[] = {
    { 0.50f, 90.0f, -10.00f, 2, kGoldMarkKerb },    /* the lap's start: pylon 0's offset */
    { 6.00f, 90.0f, -10.00f, 2, kGoldMarkKerb },    /* pylon 0 (off -11.33 m): the road's edge -10.50 m +0.50 */
    { 21.75f, 90.0f, -10.25f, 2, kGoldMarkKerb },   /* pylon 1 (off -11.43 m): the road's edge -10.75 m +0.50 */
    { 37.50f, 90.0f, -10.25f, 2, kGoldMarkKerb },   /* pylon 2 (off -11.49 m): the road's edge -10.75 m +0.50 */
    { 53.25f, 90.0f, -10.25f, 2, kGoldMarkKerb },   /* pylon 3 (off -11.52 m): the road's edge -10.75 m +0.50 */
    { 69.00f, 90.0f, -10.25f, 2, kGoldMarkKerb },   /* pylon 4 (off -11.51 m): the road's edge -10.75 m +0.50 */
    { 84.75f, 90.0f, -10.25f, 2, kGoldMarkKerb },   /* pylon 5 (off -11.46 m): the road's edge -10.75 m +0.50 */
    { 100.50f, 90.0f, -10.00f, 2, kGoldMarkKerb },  /* pylon 6 (off -11.38 m): the road's edge -10.50 m +0.50 */
    { 116.00f, 90.0f, -10.00f, 2, kGoldMarkKerb },  /* pylon 7 (off -11.28 m): the road's edge -10.50 m +0.50 */
    { 131.75f, 90.0f, -9.75f, 2, kGoldMarkKerb },   /* pylon 8 (off -11.14 m): the road's edge -10.25 m +0.50 */
    { 147.25f, 90.0f, -9.75f, 2, kGoldMarkKerb },   /* pylon 9 (off -10.99 m): the road's edge -10.25 m +0.50 */
    { 163.00f, 90.0f, -9.50f, 2, kGoldMarkKerb },   /* pylon 10 (off -10.83 m): the road's edge -10.00 m +0.50 */
    { 178.50f, 90.0f, -9.50f, 2, kGoldMarkKerb },   /* pylon 11 (off -10.66 m): the road's edge -10.00 m +0.50 */
    { 194.00f, 90.0f, -9.25f, 2, kGoldMarkKerb },   /* pylon 12 (off -10.49 m): the road's edge -9.75 m +0.50 */
    { 209.00f, 90.0f, -9.00f, 2, kGoldMarkKerb },   /* pylon 13 (off -10.30 m): the road's edge -9.50 m +0.50 */
    { 223.25f, 90.0f, -9.00f, 2, kGoldMarkKerb },   /* pylon 14 (off -10.21 m): the road's edge -9.50 m +0.50 */
    { 237.75f, 90.0f, -9.00f, 2, kGoldMarkKerb },   /* pylon 15 (off -10.20 m): the road's edge -9.50 m +0.50 */
    { 252.25f, 90.0f, -9.00f, 2, kGoldMarkKerb },   /* pylon 16 (off -10.26 m): the road's edge -9.50 m +0.50 */
    { 266.75f, 90.0f, -9.00f, 2, kGoldMarkKerb },   /* pylon 17 (off -10.39 m): the road's edge -9.50 m +0.50 */
    { 281.25f, 90.0f, -9.25f, 2, kGoldMarkKerb },   /* pylon 18 (off -10.58 m): the road's edge -9.75 m +0.50 */
    { 295.75f, 90.0f, -9.50f, 2, kGoldMarkKerb },   /* pylon 19 (off -10.84 m): the road's edge -10.00 m +0.50 */
    { 310.25f, 90.0f, -9.75f, 2, kGoldMarkKerb },   /* pylon 20 (off -11.14 m): the road's edge -10.25 m +0.50 */
    { 325.00f, 90.0f, -10.25f, 2, kGoldMarkKerb },  /* pylon 21 (off -11.48 m): the road's edge -10.75 m +0.50 */
    { 339.75f, 90.0f, -10.50f, 2, kGoldMarkKerb },  /* pylon 22 (off -11.84 m): the road's edge -11.00 m +0.50 */
    { 354.75f, 90.0f, -11.00f, 2, kGoldMarkKerb },  /* pylon 23 (off -12.20 m): the road's edge -11.50 m +0.50 */
    { 371.25f, 90.0f, -9.75f, 2, kGoldMarkKerb },   /* pylon 24 (off -10.96 m): the road's edge -10.25 m +0.50 */
    { 384.75f, 90.0f, -9.25f, 2, kGoldMarkKerb },   /* pylon 25 (off -10.59 m): the road's edge -9.75 m +0.50 */
    { 400.25f, 90.0f, -9.50f, 2, kGoldMarkKerb },   /* pylon 26 (off -10.76 m): the road's edge -10.00 m +0.50 */
    { 415.75f, 90.0f, -9.75f, 2, kGoldMarkKerb },   /* pylon 27 (off -10.92 m): the road's edge -10.25 m +0.50 */
    { 431.25f, 90.0f, -9.75f, 2, kGoldMarkKerb },   /* pylon 28 (off -11.06 m): the road's edge -10.25 m +0.50 */
    { 447.00f, 90.0f, -10.00f, 2, kGoldMarkKerb },  /* pylon 29 (off -11.12 m): the road's edge -10.50 m +0.50 */
    { 455.50f, 90.0f, -10.00f, 2, kGoldMarkKerb },  /* the lap's end (456.5 m less 1 m): pylon 29's offset */
};

/* IB-2, the wet 100 m circle clockwise, Corvette Z06, three laps from a
 * standing start: the annex quotes the human's mean, 121.7 km/h over 25
 * samples (video Y 21:24 to 22:14, 3rd gear; its target ~120 in 3rd).
 * Held over the three laps (3 x 758.4 m on the racing line) the mean is
 * -382.4 m off raw, the human on a tighter circle (a 99-101 m radius by
 * the annex's own count).  The table holds 121 km/h on a circle 1 m
 * inside the road's inner edge at each inner pylon (on the right); without
 * the table the car left the course. */
constexpr GoldPoint kGoldIB2[] = {
    { 0.50f, 121.0f, -8.25f, 3, kGoldMarkNone },    /* the lap's start: pylon 39's offset */
    { 15.75f, 121.0f, -8.25f, 3, kGoldMarkNone },   /* pylon 39 (off -10.21 m): the road's edge -9.25 m +1.00 */
    { 42.75f, 121.0f, -9.00f, 3, kGoldMarkNone },   /* pylon 38 (off -11.09 m): the road's edge -10.00 m +1.00 */
    { 70.00f, 121.0f, -10.00f, 3, kGoldMarkNone },  /* pylon 37 (off -12.13 m): the road's edge -11.00 m +1.00 */
    { 97.50f, 121.0f, -11.00f, 3, kGoldMarkNone },  /* pylon 36 (off -12.97 m): the road's edge -12.00 m +1.00 */
    { 125.25f, 121.0f, -11.50f, 3, kGoldMarkNone }, /* pylon 35 (off -13.57 m): the road's edge -12.50 m +1.00 */
    { 153.00f, 121.0f, -11.75f, 3, kGoldMarkNone }, /* pylon 34 (off -13.92 m): the road's edge -12.75 m +1.00 */
    { 181.00f, 121.0f, -12.00f, 3, kGoldMarkNone }, /* pylon 33 (off -13.97 m): the road's edge -13.00 m +1.00 */
    { 208.75f, 121.0f, -11.75f, 3, kGoldMarkNone }, /* pylon 32 (off -13.74 m): the road's edge -12.75 m +1.00 */
    { 236.75f, 121.0f, -11.00f, 3, kGoldMarkNone }, /* pylon 31 (off -13.24 m): the road's edge -12.00 m +1.00 */
    { 260.00f, 121.0f, -10.50f, 3, kGoldMarkNone }, /* pylon 30 (off -12.65 m): the road's edge -11.50 m +1.00 */
    { 283.25f, 121.0f, -10.00f, 3, kGoldMarkNone }, /* pylon 29 (off -12.04 m): the road's edge -11.00 m +1.00 */
    { 306.25f, 121.0f, -9.50f, 3, kGoldMarkNone },  /* pylon 28 (off -11.48 m): the road's edge -10.50 m +1.00 */
    { 329.25f, 121.0f, -9.00f, 3, kGoldMarkNone },  /* pylon 27 (off -10.99 m): the road's edge -10.00 m +1.00 */
    { 352.25f, 121.0f, -8.50f, 3, kGoldMarkNone },  /* pylon 26 (off -10.58 m): the road's edge -9.50 m +1.00 */
    { 375.00f, 121.0f, -8.25f, 3, kGoldMarkNone },  /* pylon 25 (off -10.28 m): the road's edge -9.25 m +1.00 */
    { 397.75f, 121.0f, -8.00f, 3, kGoldMarkNone },  /* pylon 24 (off -10.09 m): the road's edge -9.00 m +1.00 */
    { 420.50f, 121.0f, -8.00f, 3, kGoldMarkNone },  /* pylon 23 (off -9.96 m): the road's edge -9.00 m +1.00 */
    { 443.25f, 121.0f, -8.00f, 3, kGoldMarkNone },  /* pylon 22 (off -9.99 m): the road's edge -9.00 m +1.00 */
    { 466.25f, 121.0f, -8.00f, 3, kGoldMarkNone },  /* pylon 21 (off -10.13 m): the road's edge -9.00 m +1.00 */
    { 489.25f, 121.0f, -8.25f, 3, kGoldMarkNone },  /* pylon 20 (off -10.37 m): the road's edge -9.25 m +1.00 */
    { 512.25f, 121.0f, -8.75f, 3, kGoldMarkNone },  /* pylon 19 (off -10.71 m): the road's edge -9.75 m +1.00 */
    { 535.25f, 121.0f, -9.00f, 3, kGoldMarkNone },  /* pylon 18 (off -11.13 m): the road's edge -10.00 m +1.00 */
    { 558.50f, 121.0f, -9.50f, 3, kGoldMarkNone },  /* pylon 17 (off -11.60 m): the road's edge -10.50 m +1.00 */
    { 581.50f, 121.0f, -10.00f, 3, kGoldMarkNone }, /* pylon 16 (off -12.04 m): the road's edge -11.00 m +1.00 */
    { 604.75f, 121.0f, -10.00f, 3, kGoldMarkNone }, /* pylon 15 (off -12.14 m): the road's edge -11.00 m +1.00 */
    { 628.00f, 121.0f, -10.00f, 3, kGoldMarkNone }, /* pylon 14 (off -11.96 m): the road's edge -11.00 m +1.00 */
    { 651.25f, 121.0f, -9.50f, 3, kGoldMarkNone },  /* pylon 13 (off -11.51 m): the road's edge -10.50 m +1.00 */
    { 678.25f, 121.0f, -8.75f, 3, kGoldMarkNone },  /* pylon 12 (off -10.94 m): the road's edge -9.75 m +1.00 */
    { 710.25f, 121.0f, -8.50f, 3, kGoldMarkNone },  /* pylon 11 (off -10.41 m): the road's edge -9.50 m +1.00 */
    { 742.25f, 121.0f, -8.25f, 3, kGoldMarkNone },  /* pylon 10 (off -9.77 m): the road's edge -9.25 m +1.00 */
    { 757.40f, 121.0f, -8.25f, 3, kGoldMarkNone },  /* the lap's end (758.4 m less 1 m): pylon 10's offset */
};

/* B-6, the first bends of Seattle, from a standing start: no video, a
 * human's bronze run (34.534 s) on the PC, its course distance, speed and
 * gear logged each frame.  A point every 20 m holds that run's speed and
 * gear there, but up to the lift at 375.0 m, where the test's demo's speed
 * and gear stand (the rule above kGoldB3: 34.057 s; the demo's to 459.4 m
 * took the car off the course); not the human's offset (from the
 * racing line, it took the
 * car wide and slower): the painted line's over its bends (below).  The
 * whole lap is marked manual box: the
 * computer's launch waits for 3/4 of the rev limit with the clutch free
 * (about 40 frames standing), the human's car left at once.  The run
 * starts at 5020.25 m, before the line (the lap 5022.1 m), hence the last
 * two points.  At 1.03 times the table's speeds the car finished in
 * 34.408 s, at 1.04 in 34.305 s, at 1.05 in 34.395 s: scale 1.04, clean
 * with both scales 0.01 away from it clean and slower, bronze.  The course
 * paints a single red dash at 547.5 m (its braking point, the annex's "brake
 * on the curb after passing the brake line") and white dashes at 376.1 and
 * 384.8 m (the lift at the grey marker, no brake): the braking from 547.5 m
 * on (the run's 109.7-95.2 km/h at 500-540 m, its braking from 45 m before
 * the red, held at its 112.8 km/h), the lift from 375.0 to 385.9 m (1.1 m
 * around the dashes' centres), its points holding the higher speed of the
 * two around them.  The car reaches the red at about 104 km/h, under the
 * braking curve to 560 m (with the red's point at 112.8 km/h it braked
 * only from 550.05 m): the red's point holds 100.0 km/h scaled, so the
 * braking starts on the dash.  The test's demo brakes at 561.5 m, past the frame where
 * the port's playing of it can no longer be told from its rounding (1548
 * against 1360): not used. */
constexpr GoldPoint kGoldB6[] = {
    { 0.0f, 0.0f, 0.00f, 1, kGoldMarkManualBox }, /* the line: the launch */
    { 20.0f, 51.2f, 0.00f, 2, kGoldMarkManualBox },
    { 40.0f, 60.3f, 0.00f, 2, kGoldMarkManualBox },
    { 60.0f, 69.5f, 0.00f, 2, kGoldMarkManualBox },
    { 80.0f, 78.6f, 0.00f, 2, kGoldMarkManualBox },
    { 100.0f, 84.6f, 0.00f, 2, kGoldMarkManualBox },
    { 120.0f, 90.5f, 0.00f, 2, kGoldMarkManualBox },
    { 140.0f, 93.7f, 0.00f, 2, kGoldMarkManualBox },
    { 160.0f, 96.9f, 0.00f, 2, kGoldMarkManualBox },
    { 180.0f, 100.0f, 0.00f, 3, kGoldMarkManualBox },
    { 200.0f, 103.1f, 0.00f, 3, kGoldMarkManualBox },
    { 220.0f, 105.1f, 0.00f, 3, kGoldMarkManualBox },
    { 240.0f, 107.0f, 0.00f, 3, kGoldMarkManualBox },
    { 260.0f, 108.7f, 0.00f, 3, kGoldMarkManualBox },
    { 280.0f, 110.3f, 0.00f, 3, kGoldMarkManualBox },
    { 300.0f, 111.4f, 0.00f, 3, kGoldMarkManualBox },
    { 320.0f, 112.3f, 0.00f, 3, kGoldMarkManualBox },
    { 340.0f, 114.0f, 0.00f, 3, kGoldMarkManualBox },
    { 354.07f, 115.4f, -0.15f, 3, kGoldMarkManualBox },
    { 360.0f, 116.0f, -0.89f, 3, kGoldMarkManualBox },
    { 367.36f, 116.9f, -1.74f, 3, kGoldMarkManualBox },
    { 375.0f, 117.5f, -1.98f, 3, kGoldMarkManualBox | kGoldMarkLift }, /* white 376.1-384.8 m */
    { 376.11f, 117.5f, -1.99f, 3, kGoldMarkManualBox | kGoldMarkLift },
    { 380.0f, 112.0f, -1.95f, 3, kGoldMarkManualBox | kGoldMarkLift },
    { 385.9f, 112.0f, -1.80f, 3, kGoldMarkManualBox },
    { 400.0f, 109.5f, -1.23f, 3, kGoldMarkManualBox },
    { 415.97f, 110.8f, -0.43f, 3, kGoldMarkManualBox },
    { 420.0f, 110.8f, 0.00f, 3, kGoldMarkManualBox },
    { 440.0f, 112.7f, 0.00f, 3, kGoldMarkManualBox },
    { 460.0f, 112.8f, 0.00f, 3, kGoldMarkManualBox },
    { 480.0f, 112.8f, 0.48f, 3, kGoldMarkManualBox },
    { 500.0f, 112.8f, 1.96f, 3, kGoldMarkManualBox },
    { 514.16f, 112.8f, 3.05f, 3, kGoldMarkManualBox },
    { 520.0f, 112.8f, 2.94f, 3, kGoldMarkManualBox },
    { 522.61f, 112.8f, 2.79f, 3, kGoldMarkManualBox },
    { 540.0f, 112.8f, 0.79f, 3, kGoldMarkManualBox },
    { 547.5f, 96.2f, 0.15f, 3, kGoldMarkManualBox | kGoldMarkBrake }, /* the red dash; 100.0 km/h scaled */
    { 560.0f, 88.5f, 0.44f, 3, kGoldMarkManualBox },
    { 574.24f, 88.5f, 0.79f, 3, kGoldMarkManualBox },
    { 580.0f, 75.0f, 0.72f, 2, kGoldMarkManualBox },
    { 595.05f, 75.0f, 0.29f, 2, kGoldMarkManualBox },
    { 600.0f, 74.0f, 0.00f, 2, kGoldMarkManualBox },
    { 620.0f, 74.2f, 0.00f, 2, kGoldMarkManualBox },
    { 640.0f, 75.2f, 0.00f, 2, kGoldMarkManualBox },
    { 660.0f, 79.6f, 0.00f, 2, kGoldMarkManualBox },
    { 680.0f, 85.8f, 0.00f, 2, kGoldMarkManualBox },
    { 700.0f, 90.5f, 0.00f, 2, kGoldMarkManualBox },
    { 720.0f, 92.2f, 0.00f, 3, kGoldMarkManualBox },
    { 740.0f, 96.0f, 0.00f, 3, kGoldMarkManualBox },
    { 760.0f, 99.7f, 0.00f, 3, kGoldMarkManualBox },
    { 780.0f, 103.2f, 0.00f, 3, kGoldMarkManualBox },
    { 800.0f, 106.5f, 0.00f, 3, kGoldMarkManualBox },
    { 820.0f, 109.5f, 0.00f, 3, kGoldMarkManualBox },
    { 840.0f, 112.8f, 0.00f, 3, kGoldMarkManualBox },
    { 860.0f, 115.7f, 0.00f, 3, kGoldMarkManualBox },
    { 880.0f, 118.3f, 0.00f, 3, kGoldMarkManualBox },
    { 5020.0f, 0.0f, 0.00f, 1, kGoldMarkManualBox }, /* the grid, before the line (the run from 5020.25 m): the launch */
    { 5022.5f, 0.0f, 0.00f, 1, kGoldMarkNone }, /* past the lap's end (5022.1 m) */
};

/* The braking points and lifts the licence courses paint (a 3D model of
 * dashes drawn over the road, CourseData model6C: red where to brake, white
 * where to lift) and the tests' demos (data_US/demo/<event>, a gold lap's
 * inputs played on the port, its per-frame log) give the tests below their
 * points: the braking point (kGoldMarkBrake) at the demo's first brake
 * where the port's playing of it still holds (at or before the frame where
 * the port's two rounding modes drift 1 m apart) and it does not come after
 * the red's start, at the red's start otherwise (B-8: the demo brakes 3.1 m
 * past it); then the demo's lowest speed and its metre where its braking
 * ends.  The lifts (kGoldMarkLift) over the white dashes, from 1.1 m before
 * the first dash's centre to 1.1 m past the last's (half a dash).
 * The demo's speed and gear (a sample every 40 m driven and at each change
 * of its brake, lift or neither, from the START line on; in B-2, B-3, B-6 and
 * A-3 up to the table's first braking or lift point, in B-7, B-8, A-6 and A-8
 * up to that same frame where the port's playing still holds): each of the
 * table's rows in that stretch, but a braking point, holds the demo's speed
 * at its metre (straight between two samples), and a sample with no row
 * within 20 m goes in, with the table's offset there (0 outside a painted
 * stretch) and the marks of the row before it less the braking point.  Held
 * on to the bends past the braking point, those speeds took B-3 and B-6
 * off the course (the demo takes the bend on its own line, not on line 6
 * and the paint's offset); B-8 at 0.97 of them, A-6 at 0.98 and A-8 at
 * 0.95 finished faster than at 1.0 (A-8 left the course at 0.97 and 1.0).
 * A-6, A-3 and B-6, whose tables stand above, take them by the same rule.
 * B-4, B-5, A-2 and A-7 keep no demo
 * speed: with them B-4 failed (slow) and the others finished slower.
 * No speed held
 * elsewhere: the computer's.
 * The painted line's offset from the racing line (its dashes' lateral from
 * line 6 at their own course distance, left +) is these tables' offset (not
 * B-3's: following it there the car slid on the braking and lost the
 * silver), and B-6's, A-2's, A-3's and A-6's (its first right only, to
 * 379 m: on the long left the car ran 9 m wide and off), over each bend
 * the paint marks (a group of red, pink, white or light-blue dashes): from
 * the last dash before the group within 0.5 m of line 6 to the first such
 * dash after it, so the aim
 * does not jump where the stretch starts or ends.  A row at each end and,
 * between them, at the dashes the straight line between two kept rows
 * misses by more than 0.25 m; a table's own rows in the stretch take the
 * line's offset at their metre.  A row put in between two rows holds the
 * higher of their speeds when both hold one (no cap or braking changes),
 * the marks of the row before it less the braking point; before the
 * table's first row or past its last, no speed and no mark. */
constexpr GoldPoint kGoldB3[] = {
    { 39.1f, 65.8f, 0.00f, 2, kGoldMarkNone },
    { 79.6f, 89.0f, 0.00f, 2, kGoldMarkNone },
    { 120.0f, 99.7f, 0.00f, 3, kGoldMarkNone },
    { 160.7f, 109.7f, 0.00f, 3, kGoldMarkNone },
    { 200.9f, 118.3f, 0.00f, 3, kGoldMarkNone },
    { 241.7f, 126.1f, 0.00f, 3, kGoldMarkNone },
    { 282.3f, 131.7f, 0.00f, 3, kGoldMarkNone },
    { 324.5f, 135.6f, 0.00f, 3, kGoldMarkNone },
    { 365.4f, 139.4f, 0.00f, 4, kGoldMarkNone },
    { 407.3f, 144.7f, 0.00f, 4, kGoldMarkNone },
    { 448.2f, 150.3f, 0.00f, 4, kGoldMarkNone },
    { 490.6f, 155.3f, 0.00f, 4, kGoldMarkNone },
    { 543.0f, 0.0f, 0.0f, 4, kGoldMarkBrake },   /* the demo's first brake (156.2 km/h); red from 544.8 m */
    { 577.9f, 101.3f, 0.0f, 3, kGoldMarkNone },  /* its braking's end and lowest speed */
};
constexpr GoldPoint kGoldB4[] = {
    { 422.18f, 0.0f, -0.49f, 4, kGoldMarkNone },
    { 525.7f, 0.0f, -1.01f, 4, kGoldMarkBrake },   /* the demo's first brake (168.8 km/h); red from 530.2 m */
    { 530.17f, 0.0f, -1.07f, 4, kGoldMarkNone },
    { 570.0f, 103.0f, -3.52f, 2, kGoldMarkNone },  /* its braking's end and lowest speed */
    { 578.56f, 0.0f, -3.76f, 2, kGoldMarkNone },
    { 586.74f, 0.0f, -3.30f, 2, kGoldMarkNone },
    { 613.24f, 0.0f, -0.37f, 2, kGoldMarkNone },
    { 659.21f, 0.0f, -0.36f, 2, kGoldMarkNone },
    { 683.46f, 0.0f, -1.48f, 2, kGoldMarkNone },
    { 724.95f, 0.0f, -5.66f, 2, kGoldMarkNone },
    { 737.39f, 0.0f, -4.97f, 2, kGoldMarkNone },
    { 774.22f, 0.0f, -0.21f, 2, kGoldMarkNone },
};
constexpr GoldPoint kGoldB5[] = {
    { 363.19f, 0.0f, -0.44f, 3, kGoldMarkNone },
    { 370.6f, 0.0f, -0.80f, 3, kGoldMarkLift },    /* white 371.7-384.3 m */
    { 371.75f, 0.0f, -0.82f, 3, kGoldMarkLift },
    { 385.4f, 0.0f, -0.62f, 3, kGoldMarkNone },
    { 396.54f, 0.0f, -0.49f, 3, kGoldMarkNone },
    { 538.15f, 0.0f, 0.18f, 3, kGoldMarkNone },
    { 551.02f, 0.0f, -0.30f, 3, kGoldMarkNone },
    { 554.4f, 0.0f, -0.12f, 3, kGoldMarkLift },    /* white 555.5 m */
    { 556.6f, 0.0f, 0.03f, 3, kGoldMarkNone },
    { 573.05f, 0.0f, 0.85f, 3, kGoldMarkNone },
    { 599.21f, 0.0f, 0.47f, 3, kGoldMarkNone },
};
constexpr GoldPoint kGoldB7[] = {
    { 37.3f, 55.5f, 0.00f, 2, kGoldMarkNone },
    { 78.4f, 75.1f, 0.00f, 2, kGoldMarkNone },
    { 119.2f, 88.2f, 0.00f, 2, kGoldMarkNone },
    { 160.8f, 94.5f, 0.00f, 3, kGoldMarkNone },
    { 201.8f, 100.8f, 0.00f, 3, kGoldMarkNone },
    { 242.9f, 106.1f, 0.00f, 3, kGoldMarkNone },
    { 283.2f, 109.2f, 0.00f, 3, kGoldMarkNone },
    { 324.9f, 116.4f, 0.00f, 3, kGoldMarkNone },
    { 366.5f, 120.3f, 0.00f, 3, kGoldMarkNone },
    { 416.09f, 122.1f, 0.06f, 3, kGoldMarkNone },
    { 424.1f, 120.9f, -0.62f, 3, kGoldMarkLift },    /* white 425.2-429.4 m */
    { 429.39f, 119.8f, -1.28f, 3, kGoldMarkLift },
    { 430.5f, 119.7f, -1.46f, 3, kGoldMarkNone },
    { 446.24f, 118.1f, -4.20f, 3, kGoldMarkNone },
    { 454.94f, 117.2f, -4.62f, 3, kGoldMarkNone },
    { 468.54f, 115.8f, -4.14f, 3, kGoldMarkNone },
    { 499.37f, 114.5f, -0.15f, 3, kGoldMarkNone },
    { 503.56f, 114.3f, 0.22f, 3, kGoldMarkNone },
    { 532.68f, 115.3f, 2.65f, 3, kGoldMarkNone },
    { 549.82f, 116.4f, 3.05f, 3, kGoldMarkNone },
    { 575.99f, 118.2f, 2.35f, 3, kGoldMarkNone },
    { 587.8f, 117.6f, 1.04f, 3, kGoldMarkLift },    /* white 588.9-605.4 m */
    { 597.27f, 112.2f, 0.02f, 3, kGoldMarkLift },
    { 606.5f, 106.1f, -0.50f, 3, kGoldMarkNone },
    { 609.30f, 105.1f, -0.59f, 3, kGoldMarkNone },
    { 668.19f, 104.0f, -1.28f, 3, kGoldMarkNone },
    { 695.13f, 105.6f, -0.30f, 3, kGoldMarkNone },
    { 738.6f, 107.8f, 0.00f, 3, kGoldMarkNone },
    { 779.0f, 113.3f, 0.00f, 3, kGoldMarkNone },
    { 819.5f, 119.5f, 0.00f, 3, kGoldMarkNone },
    { 861.3f, 121.6f, 0.00f, 3, kGoldMarkNone },
    { 903.1f, 123.7f, 0.00f, 3, kGoldMarkNone },
    { 912.4f, 124.5f, 0.00f, 3, kGoldMarkNone },
};
constexpr GoldPoint kGoldB8[] = {
    { 38.1f, 70.1f, 0.00f, 2, kGoldMarkNone },
    { 78.9f, 88.3f, 0.00f, 2, kGoldMarkNone },
    { 120.0f, 99.9f, 0.00f, 2, kGoldMarkNone },
    { 160.3f, 108.3f, 0.00f, 2, kGoldMarkNone },
    { 200.7f, 110.8f, 0.00f, 2, kGoldMarkNone },
    { 241.3f, 111.7f, 0.00f, 2, kGoldMarkNone },
    { 281.4f, 113.6f, 0.00f, 3, kGoldMarkNone },
    { 321.4f, 117.7f, 0.00f, 3, kGoldMarkNone },
    { 358.10f, 127.3f, 0.21f, 3, kGoldMarkNone },
    { 367.3f, 0.0f, 0.35f, 3, kGoldMarkBrake },   /* the red's start (the demo's first brake 370.4 m) */
    { 371.69f, 125.5f, 0.29f, 3, kGoldMarkNone },
    { 382.7f, 103.8f, -0.59f, 3, kGoldMarkNone },  /* the demo's braking's end and lowest speed */
    { 388.38f, 98.0f, -1.05f, 2, kGoldMarkNone },
    { 404.41f, 96.8f, -1.77f, 2, kGoldMarkNone },
    { 416.98f, 99.7f, -1.12f, 2, kGoldMarkNone },
    { 425.56f, 0.0f, 0.07f, 2, kGoldMarkNone },
    { 596.45f, 0.0f, -0.39f, 2, kGoldMarkNone },
    { 621.05f, 0.0f, -2.26f, 2, kGoldMarkNone },
    { 640.41f, 0.0f, -2.09f, 2, kGoldMarkNone },
    { 704.87f, 0.0f, 1.97f, 2, kGoldMarkNone },
    { 755.71f, 0.0f, 7.22f, 2, kGoldMarkNone },
    { 768.82f, 0.0f, 7.88f, 2, kGoldMarkNone },
    { 782.24f, 0.0f, 7.00f, 2, kGoldMarkNone },
    { 819.60f, 0.0f, 0.97f, 2, kGoldMarkNone },
    { 829.30f, 0.0f, -0.02f, 2, kGoldMarkNone },
    { 838.92f, 0.0f, -0.29f, 2, kGoldMarkNone },
    { 866.76f, 0.0f, 0.02f, 2, kGoldMarkNone },
};
constexpr GoldPoint kGoldA7[] = {
    { 292.46f, 0.0f, 0.12f, 3, kGoldMarkNone },
    { 297.7f, 0.0f, 0.14f, 3, kGoldMarkBrake },   /* the demo's first brake (145.9 km/h); red from 304.8 m */
    { 309.83f, 0.0f, 0.09f, 3, kGoldMarkNone },
    { 319.0f, 115.4f, -0.33f, 2, kGoldMarkNone },  /* its braking's end and lowest speed */
    { 327.57f, 0.0f, -1.16f, 2, kGoldMarkNone },
    { 335.52f, 0.0f, -2.45f, 2, kGoldMarkNone },
    { 345.05f, 0.0f, -3.03f, 2, kGoldMarkNone },
    { 355.74f, 0.0f, -2.56f, 2, kGoldMarkNone },
    { 374.21f, 0.0f, -0.46f, 2, kGoldMarkNone },
};
/* A-8: its braking point, the painted line's offset and the demo's speed
 * and gear together.  With the braking point alone the car held the full
 * throttle to it, reached 183 km/h on the long bend before it and left the
 * course; with the demo's speeds at 0.95 (scale) it finished in 16.157 s
 * (at 0.96 slower, at 0.97 and 1.0 off the course). */
constexpr GoldPoint kGoldA8[] = {
    { 26.5f, 166.2f, 0.00f, 4, kGoldMarkNone },
    { 67.1f, 172.3f, 0.00f, 4, kGoldMarkNone },
    { 109.1f, 176.9f, 0.00f, 4, kGoldMarkNone },
    { 151.5f, 178.8f, 0.00f, 4, kGoldMarkNone },
    { 204.03f, 181.2f, 0.37f, 4, kGoldMarkNone },
    { 237.46f, 178.6f, 1.93f, 4, kGoldMarkNone },
    { 263.30f, 178.1f, 2.56f, 4, kGoldMarkNone },
    { 290.74f, 177.4f, 2.65f, 4, kGoldMarkNone },
    { 316.38f, 176.7f, 1.89f, 4, kGoldMarkNone },
    { 326.9f, 0.0f, 2.87f, 4, kGoldMarkBrake },   /* the demo's first brake (176.6 km/h); red from 340.6 m */
    { 340.57f, 159.9f, 4.14f, 4, kGoldMarkNone },
    { 372.38f, 119.7f, 5.94f, 3, kGoldMarkNone },
    { 387.37f, 95.9f, 7.53f, 3, kGoldMarkNone },
    { 393.57f, 86.1f, 7.45f, 3, kGoldMarkNone },
    { 395.3f, 83.3f, 7.27f, 3, kGoldMarkNone },   /* its braking's end and lowest speed */
    { 405.00f, 75.7f, 5.78f, 2, kGoldMarkNone },
    { 425.58f, 0.0f, 0.42f, 2, kGoldMarkNone },
};

/* B-2, the test course from a standing start to a stop: the test's demo's
 * speed and gear (data_US/demo/L0B0002 played on the port, a row every 40 m
 * driven) up to its first brake at 867.5 m, the course painting no braking
 * point; the braking and the stop are the computer's (with the demo's
 * speeds to its stop the car finished slow). */
constexpr GoldPoint kGoldB2[] = {
    { 38.9f, 81.1f, 0.00f, 2, kGoldMarkNone },
    { 79.3f, 107.5f, 0.00f, 2, kGoldMarkNone },
    { 119.5f, 121.3f, 0.00f, 3, kGoldMarkNone },
    { 159.8f, 134.5f, 0.00f, 3, kGoldMarkNone },
    { 201.4f, 146.6f, 0.00f, 3, kGoldMarkNone },
    { 243.5f, 155.3f, 0.00f, 4, kGoldMarkNone },
    { 284.8f, 163.1f, 0.00f, 4, kGoldMarkNone },
    { 325.0f, 170.1f, 0.00f, 4, kGoldMarkNone },
    { 366.8f, 177.1f, 0.00f, 4, kGoldMarkNone },
    { 406.9f, 183.4f, 0.00f, 4, kGoldMarkNone },
    { 448.3f, 189.6f, 0.00f, 4, kGoldMarkNone },
    { 491.1f, 195.6f, 0.00f, 4, kGoldMarkNone },
    { 531.5f, 199.9f, 0.00f, 5, kGoldMarkNone },
    { 572.6f, 203.3f, 0.00f, 5, kGoldMarkNone },
    { 614.4f, 206.9f, 0.00f, 5, kGoldMarkNone },
    { 656.9f, 210.4f, 0.00f, 5, kGoldMarkNone },
    { 700.1f, 213.9f, 0.00f, 5, kGoldMarkNone },
    { 744.1f, 217.4f, 0.00f, 5, kGoldMarkNone },
    { 784.6f, 220.5f, 0.00f, 5, kGoldMarkNone },
    { 825.8f, 223.6f, 0.00f, 5, kGoldMarkNone },
    { 867.5f, 226.4f, 0.00f, 5, kGoldMarkNone },
};

/* IB-8: the disc's own demo of the test (LIB0008 of the game's volume, played
 * on the port): its speed, offset from the racing line, gear and its brake at
 * 537.1 m, a row every 40 m driven, up to frame 1116 (812.2 m), where the
 * port's two rounding modes put the replayed car 1 m apart.  A last point
 * 120 m on (no speed, the racing line) hands the rest to the computer: past
 * a table's last point the car holds that point's offset.  Scale 0.99: at
 * the demo's own speeds the car left the course in the bend after the
 * brake. */
constexpr GoldPoint kGoldIB8[] = {
    { 6.9f, 195.4f, 0.00f, 4, kGoldMarkNone },
    { 47.2f, 199.7f, -0.19f, 4, kGoldMarkNone },
    { 88.2f, 203.5f, -1.18f, 4, kGoldMarkNone },
    { 129.9f, 206.2f, -2.61f, 5, kGoldMarkNone },
    { 172.3f, 209.8f, -3.63f, 5, kGoldMarkNone },
    { 215.4f, 213.3f, -4.22f, 5, kGoldMarkNone },
    { 259.1f, 216.5f, -4.64f, 5, kGoldMarkNone },
    { 299.5f, 219.1f, -5.05f, 5, kGoldMarkNone },
    { 340.2f, 221.1f, -5.83f, 5, kGoldMarkNone },
    { 381.4f, 223.0f, -6.93f, 5, kGoldMarkNone },
    { 422.7f, 224.2f, -7.78f, 5, kGoldMarkNone },
    { 464.2f, 222.1f, -5.55f, 5, kGoldMarkNone },
    { 507.9f, 217.8f, 0.37f, 5, kGoldMarkNone },
    { 528.5f, 215.3f, 2.38f, 5, kGoldMarkNone },
    { 537.1f, 212.3f, 3.08f, 5, kGoldMarkBrake },
    { 577.7f, 178.0f, 3.96f, 4, kGoldMarkNone },
    { 619.3f, 123.8f, 1.18f, 2, kGoldMarkNone },
    { 621.6f, 120.3f, 1.01f, 2, kGoldMarkNone },
    { 634.6f, 113.5f, 0.49f, 2, kGoldMarkNone },
    { 676.2f, 112.4f, -0.49f, 3, kGoldMarkNone },
    { 697.2f, 112.8f, -0.30f, 3, kGoldMarkNone },
    { 699.5f, 112.1f, -0.24f, 3, kGoldMarkNone },
    { 739.5f, 112.4f, 2.12f, 3, kGoldMarkNone },
    { 780.4f, 117.1f, 3.67f, 3, kGoldMarkNone },
    { 812.2f, 122.9f, 2.05f, 3, kGoldMarkNone },
    { 932.2f, 0.0f, 0.00f, 3, kGoldMarkNone },
};

/* IA-2: the disc's demo (LIA0002, played on the port): speed, offset and
 * gear from the START line on (its brake on the run-up, before the line, is
 * left out with the run-up), a row every 40 m driven, up to frame 1064
 * (503.9 m), where the port's two rounding modes drift 1 m apart; a last
 * point 40 m on (no speed, the racing line), then the computer. */
constexpr GoldPoint kGoldIA2[] = {
    { 20.2f, 112.7f, -1.66f, 3, kGoldMarkNone },
    { 61.4f, 123.8f, -1.13f, 3, kGoldMarkNone },
    { 102.5f, 136.1f, -2.63f, 3, kGoldMarkNone },
    { 142.5f, 148.0f, -5.21f, 3, kGoldMarkNone },
    { 182.5f, 156.7f, -7.56f, 4, kGoldMarkNone },
    { 223.7f, 164.0f, -8.88f, 4, kGoldMarkNone },
    { 265.9f, 171.3f, -9.17f, 4, kGoldMarkNone },
    { 307.7f, 176.5f, -7.34f, 4, kGoldMarkNone },
    { 348.6f, 177.4f, 1.18f, 4, kGoldMarkNone },
    { 389.5f, 178.0f, 3.60f, 4, kGoldMarkNone },
    { 430.3f, 181.2f, 0.41f, 4, kGoldMarkNone },
    { 473.1f, 183.0f, 0.99f, 4, kGoldMarkNone },
    { 503.9f, 183.3f, 1.26f, 4, kGoldMarkNone },
    { 543.9f, 0.0f, 0.00f, 4, kGoldMarkNone },
};

/* IA-3: the disc's demo (LIA0003, played on the port): speed, offset, gear
 * and its brake at 417.9 m, a row every 40 m driven, up to 529.6 m (frame
 * 940), the row before the one at the port's 1 m drift between its two
 * rounding modes (frame 952, 536.6 m) left out; then the computer, holding
 * the last offset. */
constexpr GoldPoint kGoldIA3[] = {
    { 32.0f, 130.6f, 0.11f, 4, kGoldMarkNone },
    { 74.2f, 138.0f, -0.99f, 4, kGoldMarkNone },
    { 114.7f, 144.1f, -1.70f, 4, kGoldMarkNone },
    { 155.3f, 148.8f, 0.70f, 4, kGoldMarkNone },
    { 197.1f, 153.9f, 1.36f, 4, kGoldMarkNone },
    { 238.3f, 156.3f, 2.53f, 4, kGoldMarkNone },
    { 281.0f, 157.1f, 1.25f, 4, kGoldMarkNone },
    { 322.2f, 162.0f, 0.67f, 4, kGoldMarkNone },
    { 364.6f, 163.9f, 1.00f, 4, kGoldMarkNone },
    { 404.8f, 163.3f, 0.14f, 4, kGoldMarkNone },
    { 411.4f, 163.4f, -0.65f, 4, kGoldMarkNone },
    { 417.9f, 161.0f, -1.36f, 4, kGoldMarkBrake },
    { 443.6f, 125.3f, -5.18f, 3, kGoldMarkNone },
    { 448.2f, 122.7f, -5.47f, 3, kGoldMarkNone },
    { 488.8f, 123.8f, -1.09f, 3, kGoldMarkNone },
    { 529.6f, 127.4f, 4.42f, 4, kGoldMarkNone },
};

/* IA-6: the disc's demo (LIA0006, played on the port): speed, offset, gear
 * and its brake at 121.5 m, a row every 40 m driven, up to 297.2 m (frame
 * 732; the port's two rounding modes drift 1 m apart at frame 752,
 * 311.6 m); then the computer, holding the last offset.  Scale 1.01. */
constexpr GoldPoint kGoldIA6[] = {
    { 40.9f, 130.2f, -1.95f, 4, kGoldMarkNone },
    { 81.0f, 141.3f, -3.89f, 4, kGoldMarkNone },
    { 118.8f, 148.1f, -2.31f, 4, kGoldMarkNone },
    { 121.5f, 145.8f, -2.02f, 4, kGoldMarkBrake },
    { 132.1f, 135.2f, -1.03f, 3, kGoldMarkNone },
    { 134.6f, 133.7f, -0.88f, 3, kGoldMarkNone },
    { 174.7f, 136.8f, 0.23f, 4, kGoldMarkNone },
    { 215.1f, 140.9f, -2.90f, 4, kGoldMarkNone },
    { 255.3f, 149.8f, 0.04f, 4, kGoldMarkNone },
    { 297.2f, 155.3f, 3.94f, 5, kGoldMarkNone },
};

/* S-3: the disc's demo (L0S0003, played on the port): speed, offset and gear,
 * a row every 40 m driven and at its lift, up to its last frame on the
 * course (1468, 764.6 m: the port's two rounding modes never drift 1 m
 * apart before it, and the replay leaves the course there); a last point
 * 40 m on (no speed, the racing line), then the computer for the rest of
 * the lap. */
constexpr GoldPoint kGoldS3[] = {
    { 23.8f, 116.9f, -0.17f, 3, kGoldMarkNone },
    { 63.9f, 121.6f, 0.10f, 3, kGoldMarkNone },
    { 105.3f, 126.5f, 0.51f, 3, kGoldMarkNone },
    { 145.8f, 129.9f, 1.96f, 3, kGoldMarkNone },
    { 186.2f, 130.9f, 1.38f, 3, kGoldMarkNone },
    { 227.6f, 131.1f, -0.10f, 3, kGoldMarkNone },
    { 268.5f, 131.7f, -0.84f, 3, kGoldMarkNone },
    { 308.7f, 132.4f, -2.11f, 3, kGoldMarkNone },
    { 349.7f, 131.0f, -1.59f, 3, kGoldMarkNone },
    { 392.0f, 131.8f, 1.08f, 3, kGoldMarkNone },
    { 434.5f, 135.1f, 2.71f, 3, kGoldMarkNone },
    { 474.5f, 137.8f, 0.87f, 3, kGoldMarkNone },
    { 515.1f, 137.3f, -0.77f, 3, kGoldMarkNone },
    { 557.1f, 135.5f, -0.74f, 3, kGoldMarkNone },
    { 598.8f, 132.7f, 1.16f, 3, kGoldMarkNone },
    { 639.7f, 131.2f, 1.33f, 3, kGoldMarkNone },
    { 680.0f, 129.9f, -0.35f, 3, kGoldMarkNone },
    { 689.5f, 129.0f, -0.90f, 3, kGoldMarkNone },
    { 710.1f, 122.1f, -0.92f, 3, kGoldMarkNone },
    { 751.5f, 114.0f, 3.18f, 3, kGoldMarkNone },
    { 764.6f, 112.9f, 3.58f, 3, kGoldMarkNone },
    { 804.6f, 0.0f, 0.00f, 3, kGoldMarkNone },
};

/* S-4: the disc's demo (L0S0004, played on the port): speed, offset, gear
 * and its brake at 346.0 m, a row every 40 m driven, up to frame 932
 * (631.8 m), where the port's two rounding modes drift 1 m apart; then the
 * computer, holding the last offset. */
constexpr GoldPoint kGoldS4[] = {
    { 26.7f, 158.0f, -0.00f, 4, kGoldMarkNone },
    { 69.5f, 171.1f, -0.00f, 4, kGoldMarkNone },
    { 112.0f, 181.7f, -0.00f, 4, kGoldMarkNone },
    { 153.3f, 190.2f, -0.00f, 4, kGoldMarkNone },
    { 196.5f, 197.7f, -0.01f, 4, kGoldMarkNone },
    { 237.4f, 203.8f, -0.01f, 4, kGoldMarkNone },
    { 279.5f, 208.2f, -0.02f, 5, kGoldMarkNone },
    { 322.3f, 212.6f, -1.06f, 5, kGoldMarkNone },
    { 338.1f, 213.8f, -1.99f, 5, kGoldMarkNone },
    { 346.0f, 209.3f, -2.07f, 4, kGoldMarkBrake },
    { 381.3f, 145.7f, 0.61f, 3, kGoldMarkNone },
    { 386.5f, 141.7f, 1.12f, 3, kGoldMarkNone },
    { 426.9f, 142.4f, 1.39f, 3, kGoldMarkNone },
    { 469.9f, 146.9f, 0.34f, 3, kGoldMarkNone },
    { 510.2f, 152.6f, 0.18f, 3, kGoldMarkNone },
    { 552.4f, 158.1f, 1.96f, 4, kGoldMarkNone },
    { 594.9f, 165.6f, 6.06f, 4, kGoldMarkNone },
    { 631.8f, 171.7f, 6.46f, 4, kGoldMarkNone },
};

/* S-8: the disc's demo (L0S0008, played on the port): speed, offset, gear
 * and its brakes at 116.2, 641.2 and 859.8 m, a row every 40 m driven, up to
 * its last frame before the replay's collision (1444, 934.4 m; the
 * port's two rounding modes never drift 1 m apart before it); a last point
 * 40 m on (no speed, the racing line), then the computer.  Scale 0.96. */
constexpr GoldPoint kGoldS8[] = {
    { 25.0f, 166.9f, 0.10f, 3, kGoldMarkNone },
    { 67.2f, 180.8f, 0.57f, 4, kGoldMarkNone },
    { 105.6f, 192.1f, 0.80f, 4, kGoldMarkNone },
    { 116.2f, 189.5f, 0.55f, 4, kGoldMarkBrake },
    { 145.0f, 124.5f, -0.70f, 2, kGoldMarkNone },
    { 158.3f, 114.6f, -0.07f, 2, kGoldMarkNone },
    { 173.6f, 109.8f, 1.14f, 2, kGoldMarkNone },
    { 178.5f, 106.5f, 1.60f, 2, kGoldMarkNone },
    { 219.5f, 119.5f, 1.73f, 3, kGoldMarkNone },
    { 262.0f, 145.2f, -0.58f, 3, kGoldMarkNone },
    { 302.4f, 164.1f, 0.81f, 3, kGoldMarkNone },
    { 343.6f, 176.2f, 1.24f, 4, kGoldMarkNone },
    { 384.0f, 186.8f, -0.03f, 4, kGoldMarkNone },
    { 426.9f, 197.8f, 0.68f, 4, kGoldMarkNone },
    { 468.2f, 207.4f, 2.82f, 4, kGoldMarkNone },
    { 511.5f, 215.1f, 1.30f, 4, kGoldMarkNone },
    { 552.4f, 221.6f, -0.89f, 4, kGoldMarkNone },
    { 593.8f, 226.7f, -1.68f, 4, kGoldMarkNone },
    { 632.6f, 231.6f, -1.97f, 4, kGoldMarkNone },
    { 641.2f, 229.3f, -1.70f, 4, kGoldMarkBrake },
    { 683.1f, 178.1f, 1.70f, 3, kGoldMarkNone },
    { 705.5f, 126.8f, 0.11f, 2, kGoldMarkNone },
    { 712.3f, 120.4f, -0.73f, 2, kGoldMarkNone },
    { 721.3f, 119.4f, -1.54f, 3, kGoldMarkNone },
    { 723.5f, 118.7f, -1.68f, 3, kGoldMarkNone },
    { 753.3f, 128.4f, -1.40f, 3, kGoldMarkNone },
    { 755.8f, 127.4f, -1.26f, 3, kGoldMarkNone },
    { 768.5f, 131.5f, -0.55f, 3, kGoldMarkNone },
    { 776.2f, 127.7f, -0.25f, 3, kGoldMarkNone },
    { 793.8f, 131.2f, 0.20f, 3, kGoldMarkNone },
    { 798.9f, 129.1f, 0.22f, 3, kGoldMarkNone },
    { 801.5f, 128.0f, 0.20f, 3, kGoldMarkNone },
    { 804.0f, 126.7f, 0.15f, 3, kGoldMarkNone },
    { 811.4f, 127.4f, -0.07f, 3, kGoldMarkNone },
    { 816.3f, 125.4f, -0.27f, 3, kGoldMarkNone },
    { 818.7f, 124.7f, -0.38f, 3, kGoldMarkNone },
    { 821.1f, 123.5f, -0.50f, 3, kGoldMarkNone },
    { 823.5f, 122.9f, -0.62f, 3, kGoldMarkNone },
    { 825.8f, 121.7f, -0.75f, 3, kGoldMarkNone },
    { 854.9f, 134.6f, -1.36f, 3, kGoldMarkNone },
    { 859.8f, 132.6f, -1.30f, 3, kGoldMarkBrake },
    { 866.7f, 118.2f, -1.39f, 2, kGoldMarkNone },
    { 877.1f, 108.6f, -0.81f, 2, kGoldMarkNone },
    { 879.0f, 106.5f, -0.64f, 2, kGoldMarkNone },
    { 880.9f, 104.2f, -0.49f, 2, kGoldMarkNone },
    { 890.6f, 103.5f, 0.03f, 2, kGoldMarkNone },
    { 894.5f, 100.6f, 0.13f, 2, kGoldMarkNone },
    { 934.4f, 113.7f, -5.77f, 2, kGoldMarkNone },
    { 974.4f, 0.0f, 0.00f, 2, kGoldMarkNone },
};

/* R-5: the disc's demo (L0R0005, played on the port): speed, offset and gear,
 * a row every 40 m driven, up to frame 492 (232.6 m), where the port's two
 * rounding modes drift 1 m apart; then the computer, holding the last
 * offset. */
constexpr GoldPoint kGoldR5[] = {
    { 25.2f, 144.0f, 1.02f, 4, kGoldMarkNone },
    { 66.0f, 152.6f, 2.53f, 4, kGoldMarkNone },
    { 106.4f, 159.8f, 4.71f, 4, kGoldMarkNone },
    { 148.7f, 163.2f, 6.02f, 5, kGoldMarkNone },
    { 188.8f, 171.9f, 7.30f, 5, kGoldMarkNone },
    { 229.4f, 175.1f, 7.98f, 5, kGoldMarkNone },
    { 232.6f, 175.1f, 7.77f, 5, kGoldMarkNone },
};

/* R-6: the disc's demo (L0R0006, played on the port): speed, offset, gear and
 * its brake at 123.2 m, a row every 40 m driven, up to frame 432 (132.4 m),
 * where the port's two rounding modes drift 1 m apart; then the computer,
 * holding the last offset. */
constexpr GoldPoint kGoldR6[] = {
    { 24.7f, 118.2f, 1.97f, 3, kGoldMarkNone },
    { 65.5f, 126.5f, -2.16f, 4, kGoldMarkNone },
    { 106.2f, 133.7f, -4.53f, 4, kGoldMarkNone },
    { 118.4f, 135.3f, -3.25f, 4, kGoldMarkNone },
    { 123.2f, 132.8f, -2.31f, 4, kGoldMarkBrake },
    { 132.4f, 120.5f, 0.21f, 3, kGoldMarkNone },
};

/* R-7: the disc's demo (L0R0007, played on the port): speed, offset, gear and
 * its brake at 44.3 m, a row every 40 m driven, up to frame 432 (72.2 m),
 * where the port's two rounding modes drift 1 m apart; then the computer,
 * holding the last offset. */
constexpr GoldPoint kGoldR7[] = {
    { 15.2f, 126.0f, 2.23f, 4, kGoldMarkNone },
    { 39.4f, 129.8f, 2.69f, 4, kGoldMarkNone },
    { 44.3f, 128.9f, 2.56f, 4, kGoldMarkBrake },
    { 57.1f, 111.2f, 2.76f, 3, kGoldMarkNone },
    { 62.8f, 107.3f, 2.90f, 3, kGoldMarkNone },
    { 72.2f, 107.2f, 3.13f, 3, kGoldMarkNone },
};

/* IB-3: the disc's demo (LIB0003, played on the port): speed, offset, gear and
 * its brake at 318.3 m, a row every 40 m driven, up to frame 1296 (717.1 m),
 * where the port's two rounding modes drift 1 m apart; then a point 120 m on
 * with no speed and no offset, and the computer. */
constexpr GoldPoint kGoldIB3[] = {
    { 26.4f, 147.0f, 1.31f, 3, kGoldMarkNone },
    { 67.7f, 151.2f, 1.90f, 4, kGoldMarkNone },
    { 110.6f, 157.1f, 1.74f, 4, kGoldMarkNone },
    { 152.0f, 162.7f, 1.75f, 4, kGoldMarkNone },
    { 192.1f, 170.4f, 1.92f, 4, kGoldMarkNone },
    { 234.0f, 176.9f, 1.93f, 4, kGoldMarkNone },
    { 277.0f, 181.6f, 1.52f, 4, kGoldMarkNone },
    { 311.5f, 184.3f, 0.92f, 4, kGoldMarkNone },
    { 318.3f, 182.8f, 0.75f, 4, kGoldMarkBrake },
    { 358.6f, 131.0f, -1.08f, 3, kGoldMarkNone },
    { 365.4f, 121.6f, -0.74f, 3, kGoldMarkNone },
    { 373.9f, 116.8f, -0.04f, 3, kGoldMarkNone },
    { 398.8f, 112.1f, 2.11f, 3, kGoldMarkNone },
    { 403.8f, 110.0f, 2.51f, 3, kGoldMarkNone },
    { 444.4f, 105.2f, 4.70f, 3, kGoldMarkNone },
    { 452.6f, 104.9f, 4.87f, 3, kGoldMarkNone },
    { 458.2f, 103.0f, 4.92f, 3, kGoldMarkNone },
    { 483.8f, 98.9f, 4.17f, 2, kGoldMarkNone },
    { 492.5f, 94.0f, 3.20f, 2, kGoldMarkNone },
    { 533.8f, 97.8f, 0.33f, 2, kGoldMarkNone },
    { 575.7f, 105.9f, 1.06f, 3, kGoldMarkNone },
    { 616.3f, 105.5f, -2.29f, 3, kGoldMarkNone },
    { 657.8f, 110.8f, -1.18f, 3, kGoldMarkNone },
    { 698.8f, 117.0f, -0.15f, 3, kGoldMarkNone },
    { 717.1f, 111.1f, -1.81f, 3, kGoldMarkNone },
    { 837.1f, 0.0f, 0.00f, 3, kGoldMarkNone },
};

/* IB-4: the disc's demo (LIB0004, played on the port): speed, offset and gear,
 * a row every 40 m driven, up to 398.1 m (frame 728; the two rounding modes
 * drift 1 m apart only at frame 1372); then a point 40 m on with no speed and
 * no offset, and the computer. */
constexpr GoldPoint kGoldIB4[] = {
    { 23.3f, 111.0f, -0.00f, 3, kGoldMarkNone },
    { 65.3f, 125.0f, -0.00f, 3, kGoldMarkNone },
    { 106.8f, 137.3f, -0.00f, 3, kGoldMarkNone },
    { 149.1f, 147.9f, -0.30f, 3, kGoldMarkNone },
    { 189.5f, 155.9f, -1.41f, 3, kGoldMarkNone },
    { 231.5f, 161.3f, -2.76f, 4, kGoldMarkNone },
    { 273.0f, 164.9f, -2.89f, 4, kGoldMarkNone },
    { 315.2f, 169.2f, -1.66f, 4, kGoldMarkNone },
    { 355.3f, 173.2f, 0.10f, 4, kGoldMarkNone },
    { 398.1f, 177.7f, 0.15f, 4, kGoldMarkNone },
    { 438.1f, 0.0f, 0.00f, 4, kGoldMarkNone },
};

/* IB-5: the disc's demo (LIB0005, played on the port): speed, offset and gear,
 * a row every 40 m driven, up to frame 1148 (428.3 m), where the port's two
 * rounding modes drift 1 m apart; then a point 40 m on with no speed and no
 * offset, and the computer. */
constexpr GoldPoint kGoldIB5[] = {
    { 38.7f, 72.0f, -2.43f, 2, kGoldMarkNone },
    { 78.7f, 99.4f, -1.50f, 2, kGoldMarkNone },
    { 120.1f, 112.2f, 1.60f, 3, kGoldMarkNone },
    { 161.5f, 121.5f, 0.44f, 3, kGoldMarkNone },
    { 202.6f, 128.9f, -0.90f, 3, kGoldMarkNone },
    { 243.1f, 133.8f, -1.61f, 3, kGoldMarkNone },
    { 284.6f, 135.8f, -1.44f, 3, kGoldMarkNone },
    { 326.2f, 139.0f, -0.58f, 3, kGoldMarkNone },
    { 367.1f, 141.5f, 1.29f, 3, kGoldMarkNone },
    { 409.5f, 144.9f, 3.75f, 3, kGoldMarkNone },
    { 428.3f, 147.8f, 2.43f, 3, kGoldMarkNone },
    { 468.3f, 0.0f, 0.00f, 3, kGoldMarkNone },
};

/* S-5: the disc's demo (L0S0005, played on the port): speed, offset and gear,
 * a row every 40 m driven, up to 588.8 m (frame 1144; the two rounding modes
 * drift 1 m apart only at frame 2356); then a point 40 m on with no speed and
 * no offset, and the computer. */
constexpr GoldPoint kGoldS5[] = {
    { 23.1f, 118.9f, -0.00f, 3, kGoldMarkNone },
    { 63.6f, 124.0f, -0.00f, 3, kGoldMarkNone },
    { 105.6f, 127.3f, -0.00f, 4, kGoldMarkNone },
    { 146.2f, 130.7f, -0.00f, 4, kGoldMarkNone },
    { 187.9f, 134.1f, -0.08f, 4, kGoldMarkNone },
    { 228.0f, 136.6f, -1.37f, 4, kGoldMarkNone },
    { 268.8f, 138.4f, -2.09f, 4, kGoldMarkNone },
    { 310.1f, 141.1f, -0.93f, 4, kGoldMarkNone },
    { 351.4f, 144.7f, 2.17f, 4, kGoldMarkNone },
    { 361.9f, 144.8f, 2.61f, 4, kGoldMarkNone },
    { 374.9f, 142.7f, 2.65f, 4, kGoldMarkNone },
    { 416.8f, 138.2f, 1.75f, 4, kGoldMarkNone },
    { 450.5f, 132.2f, 1.40f, 4, kGoldMarkNone },
    { 465.6f, 128.7f, 1.26f, 4, kGoldMarkNone },
    { 507.4f, 125.8f, 0.73f, 4, kGoldMarkNone },
    { 548.4f, 123.8f, 0.42f, 4, kGoldMarkNone },
    { 588.8f, 122.0f, 0.96f, 4, kGoldMarkNone },
    { 628.8f, 0.0f, 0.00f, 4, kGoldMarkNone },
};

/* R-8: the disc's demo (L0R0008, played on the port): speed, offset, gear and
 * its brake at 147.7 m, a row every 40 m driven, up to 398.7 m (frame 888; the
 * two rounding modes drift 1 m apart only at frame 1080); then a point 40 m on
 * with no speed and no offset, and the computer. */
constexpr GoldPoint kGoldR8[] = {
    { 23.6f, 132.8f, 0.08f, 4, kGoldMarkNone },
    { 64.4f, 142.7f, 0.73f, 4, kGoldMarkNone },
    { 105.2f, 150.8f, 0.58f, 4, kGoldMarkNone },
    { 142.1f, 155.1f, 1.69f, 4, kGoldMarkNone },
    { 147.7f, 151.5f, 1.94f, 4, kGoldMarkBrake },
    { 179.7f, 98.1f, 3.31f, 3, kGoldMarkNone },
    { 192.8f, 90.5f, 2.70f, 3, kGoldMarkNone },
    { 233.7f, 100.1f, -0.80f, 3, kGoldMarkNone },
    { 274.7f, 107.5f, -7.04f, 3, kGoldMarkNone },
    { 316.6f, 116.3f, -6.91f, 3, kGoldMarkNone },
    { 357.7f, 121.0f, -2.18f, 3, kGoldMarkNone },
    { 398.7f, 123.8f, -0.53f, 3, kGoldMarkNone },
    { 438.7f, 0.0f, 0.00f, 3, kGoldMarkNone },
};

constexpr GoldTable kGoldTable[] = {
    { "L0B0001", 1.0f, (int)(sizeof kGoldB1 / sizeof kGoldB1[0]), kGoldB1 },
    { "L0A0006", 0.98f, (int)(sizeof kGoldA6 / sizeof kGoldA6[0]), kGoldA6 },
    { "L0S0001", 1.01f, (int)(sizeof kGoldS1 / sizeof kGoldS1[0]), kGoldS1 },
    { "LIA0004", 1.02f, (int)(sizeof kGoldIA4 / sizeof kGoldIA4[0]), kGoldIA4 },
    { "LIA0007", 0.99f, (int)(sizeof kGoldIA7 / sizeof kGoldIA7[0]), kGoldIA7 },
    { "LIA0008", 0.96f, (int)(sizeof kGoldIA8 / sizeof kGoldIA8[0]), kGoldIA8 },
    { "LIB0006", 0.97f, (int)(sizeof kGoldIB6 / sizeof kGoldIB6[0]), kGoldIB6 },
    { "LIB0007", 0.95f, (int)(sizeof kGoldIB7 / sizeof kGoldIB7[0]), kGoldIB7 },
    { "L0S0002", 1.0f, (int)(sizeof kGoldS2 / sizeof kGoldS2[0]), kGoldS2 },
    { "L0R0002", 1.0f, (int)(sizeof kGoldR2 / sizeof kGoldR2[0]), kGoldR2 },
    { "L0A0003", 1.02f,(int)(sizeof kGoldA3 / sizeof kGoldA3[0]), kGoldA3 },
    { "L0A0002", 1.0f, (int)(sizeof kGoldA2 / sizeof kGoldA2[0]), kGoldA2 },
    { "LIA0005", 0.86f, (int)(sizeof kGoldIA5 / sizeof kGoldIA5[0]), kGoldIA5 },
    { "LIA0001", 1.0f, (int)(sizeof kGoldIA1 / sizeof kGoldIA1[0]), kGoldIA1 },
    { "L0A0004", 1.0f, (int)(sizeof kGoldA4 / sizeof kGoldA4[0]), kGoldA4 },
    { "L0A0005", 1.0f, (int)(sizeof kGoldA5 / sizeof kGoldA5[0]), kGoldA5 },
    { "LIB0001", 1.0f, (int)(sizeof kGoldIB1 / sizeof kGoldIB1[0]), kGoldIB1 },
    { "LIB0002", 1.0f, (int)(sizeof kGoldIB2 / sizeof kGoldIB2[0]), kGoldIB2 },
    { "L0B0006", 1.04f, (int)(sizeof kGoldB6 / sizeof kGoldB6[0]), kGoldB6 },
    { "L0B0003", 1.0f, (int)(sizeof kGoldB3 / sizeof kGoldB3[0]), kGoldB3 },
    { "L0B0004", 1.0f, (int)(sizeof kGoldB4 / sizeof kGoldB4[0]), kGoldB4 },
    { "L0B0005", 1.0f, (int)(sizeof kGoldB5 / sizeof kGoldB5[0]), kGoldB5 },
    { "L0B0007", 1.0f, (int)(sizeof kGoldB7 / sizeof kGoldB7[0]), kGoldB7 },
    { "L0B0008", 0.97f, (int)(sizeof kGoldB8 / sizeof kGoldB8[0]), kGoldB8 },
    { "L0A0007", 1.0f, (int)(sizeof kGoldA7 / sizeof kGoldA7[0]), kGoldA7 },
    { "L0A0008", 0.95f, (int)(sizeof kGoldA8 / sizeof kGoldA8[0]), kGoldA8 },
    { "L0B0002", 1.0f, (int)(sizeof kGoldB2 / sizeof kGoldB2[0]), kGoldB2 },
    { "LIB0008", 0.99f, (int)(sizeof kGoldIB8 / sizeof kGoldIB8[0]), kGoldIB8 },
    { "LIA0002", 1.0f, (int)(sizeof kGoldIA2 / sizeof kGoldIA2[0]), kGoldIA2 },
    { "LIA0003", 1.0f, (int)(sizeof kGoldIA3 / sizeof kGoldIA3[0]), kGoldIA3 },
    { "LIA0006", 1.01f, (int)(sizeof kGoldIA6 / sizeof kGoldIA6[0]), kGoldIA6 },
    { "L0S0003", 1.0f, (int)(sizeof kGoldS3 / sizeof kGoldS3[0]), kGoldS3 },
    { "L0S0004", 1.0f, (int)(sizeof kGoldS4 / sizeof kGoldS4[0]), kGoldS4 },
    { "L0S0008", 0.96f, (int)(sizeof kGoldS8 / sizeof kGoldS8[0]), kGoldS8 },
    { "L0R0005", 1.0f, (int)(sizeof kGoldR5 / sizeof kGoldR5[0]), kGoldR5 },
    { "L0R0006", 1.0f, (int)(sizeof kGoldR6 / sizeof kGoldR6[0]), kGoldR6 },
    { "L0R0007", 1.0f, (int)(sizeof kGoldR7 / sizeof kGoldR7[0]), kGoldR7 },
    { "LIB0003", 1.0f, (int)(sizeof kGoldIB3 / sizeof kGoldIB3[0]), kGoldIB3 },
    { "LIB0004", 1.0f, (int)(sizeof kGoldIB4 / sizeof kGoldIB4[0]), kGoldIB4 },
    { "LIB0005", 1.0f, (int)(sizeof kGoldIB5 / sizeof kGoldIB5[0]), kGoldIB5 },
    { "L0S0005", 1.0f, (int)(sizeof kGoldS5 / sizeof kGoldS5[0]), kGoldS5 },
    { "L0R0008", 1.0f, (int)(sizeof kGoldR8 / sizeof kGoldR8[0]), kGoldR8 },
    { NULL, 1.0f, 0, NULL },                    /* the end */
};

struct Pylon {
    float x, y;                                 /* world (the runway's x, -z) */
    float at;                                   /* the racing line's course distance nearest to it */
    float off;                                  /* its offset from the line there (left: +), m */
    float radius;                               /* its shape's bounding sphere, m */
    bool  onRoad;                               /* on the course's surface (not beyond its edge) */
    bool  slalom;                               /* on the road or within kPathNearRoad m of its edge */
    float road[2];                              /* the road across the line there: right (-), left (+), m */
};

/* A stretch of the slalom path: station i at course distance from + i x
 * kPathStep, its offset across the racing line pathOff[first + i]. */
struct PathSeg {
    float from;
    int   first, count;
    bool  dirt;                                 /* a dirt line (kGoldMarkDirtLine), not a slalom path */
};

/* per car, cleared by pc_autopilot_license_reset */
struct LicCar {
    PcLicenseContext ctx;
    PcLicenseParams par;                        /* the test's parameters, set with the context */
    bool  driving;                              /* the autopilot drives (take .. give-back) */
    bool  profiled;                             /* the safe profile applied: the originals below kept */
    float brakeScale, slideThrottle, steerRate;
    bool  headingKnown;                         /* heading holds the last frame's */
    float heading;                              /* the velocity's heading, rad */
    float steerOffset;                          /* added to the computer's steering, rad */
    float steerCarried;                         /* the offset to take off the car's steering (carry < 1), rad */
    bool  cornered;                             /* the corner scale applied (cornerScale times par.corner) */
    int   acted;                                /* the frames the guard acted on */
    float minSpeed;                             /* the lowest speed while acting, m/s */
    bool  logged;                               /* the guard's line written for this run */
    bool  boxKnown;                             /* a stop test's box found (the stop point below) */
    float stopX, stopY;                         /* the braking point: slack beyond the middle on the racing line */
    float stopAt;                               /* the middle's course distance */
    float stopSlack;                            /* m short of it the car may stop (still on the box) */
    bool  stopLogged;                           /* the "stopped at" line written */
    int   pylonCount;                           /* the pylons below (0: none known) */
    Pylon pylon[kMaxPylons];
    float pylonNear[kMaxPylons];                /* the car's centre nearest to each this run, m */
    float pylonNearAt[kMaxPylons];              /* the car's course distance then */
    bool  runLogged;                            /* the run's start written */
    int   capActed;                             /* the frames the corner cap acted on */
    float capMin;                               /* the lowest cap then, m/s */
    int   segCount;                             /* the slalom path's stretches */
    PathSeg seg[kPathSegs];
    float pathOff[kPathMax];                    /* m across the racing line (left: +) */
    float pathSpeed[kPathMax];                  /* the corner cap's speed there, m/s (0: none) */
    int   aimTotal;                             /* the frames the aim was moved onto the slalom path */
    bool  faultLogged;                          /* the first fault written */
    bool  frames;                               /* the test build's per-frame trace on (GT3PC_LICENSE_FRAMES) */
    int   frameNo;                              /* the guard's frames this run (the trace's numbering) */
    int   lineNode;                             /* the racing line's node near the car (the trace's hint) */
    bool  stepped;                              /* the pace step taken (until the give-back) */
    int   stepFrom;                             /* speedStep before it */
    bool  gold;                                 /* the gold path drives (set with the context) */
    int   goldCount;                            /* its points below */
    GoldPoint goldPt[kGoldMax];
    float goldV[kGoldMax];                      /* each point's target, m/s (the scale applied) */
    float goldDecel;                            /* the measured deceleration, m/s^2 */
    bool  goldBraked;                           /* the last frame's brake at kGoldMeasureBrake or more */
    float goldLastSpeed;                        /* the last frame's speed, m/s */
    float goldLastD;                            /* the last frame's course distance (-1: none yet) */
    bool  aimSet;                               /* the computer's aim this frame (below), for the dirt line */
    float aimX, aimY;                           /* its point from the car, world axes, m */
    bool  lineSteered;                          /* the last frame steered by the dirt line's rule */
    float lineSteer;                            /* its steering then, rad */
    int   goldNext;                             /* the next point to pass */
    int   goldNode;                             /* the racing line's node near the car (the points' hint) */
    int   goldPassed;                           /* the points passed this run */
    float goldWorst;                            /* the largest speed difference at them, km/h */
    int   goldWorstAt;                          /* its point */
    bool  goldBrakeSeen[kGoldMax];              /* a braking point's first brake logged this run */
    int   goldAim;                              /* the frames its offset moved the aim */
    int   ptLines;                              /* the point lines (kGoldMarkPointLine) */
    PointLine ptLine[kPointLines];
    float ptX[kPointMax], ptY[kPointMax];       /* their points, world m */
    float ptS[kPointMax];                       /* each point's length along its line, m */
    float ptV[kPointMax];                       /* its curvature's speed, m/s (0: none) */
    int   ptOn;                                 /* the line the car follows, 1 + its index (0: none) */
    int   ptIdx;                                /* its point nearest to the car */
    float ptAt;                                 /* the car's length along it, m */
    float ptOff;                                /* the car's distance from it, m (left: +) */
    int   ptFrames;                             /* the frames its speeds stood this run */
    int   grassFrames;                          /* the frames wheels off kept kGrassThrottle this run */
    int   liftFrames;                           /* the frames a stretch marked lift held this run */
    int   boxLaunch;                            /* the frames the manual box put the clutch in this run */
    int   boxShifts;                            /* the upshifts it made this run */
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
    /* the race's own laps, as DynamicsConductor::attach sets them before it
     * clears them for a race behind a menu (the replay the test plays
     * after its result): the same count live and in every replay */
    c->laps = org->raceDB != NULL && org->raceDB->event != NULL
                  ? pc_race_laps(org, org->raceDB->event->numberOfLaps)
                  : rules->laps;
    c->length = runway != NULL ? runway->lapLength : 0.0f;
}

#ifdef GT3PC_LICENSE_TUNING
/* The test build's channel: GT3PC_LICENSE_PARAMS, "<key>=<value>" words
 * (lat, clear, aim, brake, corner, carry, off: not 0 for on, step: rounded)
 * over *p; true when it set any.  Read in the
 * default FPU mode: sscanf rounds to the current mode, and the game's
 * round-toward-zero turns "1.100" into 1.0999999 instead of 1.10f. */
bool read_test_params(PcLicenseParams *p)
{
    fpu::DefaultFpuMode fpu_guard;
    const char *s = getenv("GT3PC_LICENSE_PARAMS");
    bool any = false;

    while (s != NULL && *s != '\0') {
        char key[16];
        float v;
        int used = 0;

        if (sscanf(s, " %15[a-z]=%f%n", key, &v, &used) != 2 || used == 0) {
            pclog::write("PC: autopilot: license params: GT3PC_LICENSE_PARAMS not read at \"%s\"", s);
            break;
        }
        s += used;
        if (strcmp(key, "lat") == 0)
            p->lat = v;
        else if (strcmp(key, "clear") == 0)
            p->clear = v;
        else if (strcmp(key, "aim") == 0)
            p->aim = v;
        else if (strcmp(key, "brake") == 0)
            p->brake = v;
        else if (strcmp(key, "corner") == 0)
            p->corner = v;
        else if (strcmp(key, "carry") == 0)
            p->carry = v;
        else if (strcmp(key, "off") == 0)
            p->off = v != 0.0f;
        else if (strcmp(key, "step") == 0)
            p->step = (int)floorf(v + 0.5f);
        else {
            pclog::write("PC: autopilot: license params: GT3PC_LICENSE_PARAMS key \"%s\" unknown", key);
            continue;
        }
        any = true;
    }
    return any;
}

/* The test build's trace: GT3PC_LICENSE_TRACE "<from> <to>" (course
 * distances, m) logs each frame the guard runs with the car between them
 * ("PC: autopilot: trace ..."), and one frame a second anywhere while the
 * car is under 2 m/s. */
void trace_frame(RaceCarState *car, const LicCar *l, float speed, float act, int side, int off, float slip)
{
    static int frame;
    const DynCarState *st = &car->st;
    const AIDriver *ai = &car->ai;
    float from = 0.0f, to = -1.0f;
    const char *s = getenv("GT3PC_LICENSE_TRACE");

    frame++;
    if (s == NULL)
        return;
    {
        fpu::DefaultFpuMode fpu_guard;

        if (sscanf(s, "%f %f", &from, &to) != 2)
            return;
    }
    const bool in = st->lapDistance >= from && st->lapDistance <= to;
    if (!in && !(speed < 2.0f && frame % 60 == 0))
        return;
    fpu::DefaultFpuMode fpu_guard;
    pclog::write("%s: trace %.2f m %.1f km/h steer %.3f offset %.3f act %.2f side %d off %d slip %.3f throttle %.2f "
                 "brake %.2f state %d recover %d corner %d seg %.1f next %.1f km/h",
                 prefix(car), (double)st->lapDistance, (double)(speed * kMsToKmh), (double)ai->steer,
                 (double)l->steerOffset, (double)act, side, off, (double)slip, (double)ai->throttle,
                 (double)ai->brake, (int)ai->state, (int)ai->recover, (int)ai->corner,
                 (double)(ai->segSpeed * kMsToKmh), (double)(ai->nextSpeed * kMsToKmh));
}

int line_frame(CourseLines *cl, int hint, float d, float *x, float *y, float *h, float *nx, float *ny);
float path_offset(const LicCar *l, float d);
bool in_dirt_line(const LicCar *l, float d);

/* What the guard saw and did in a frame, for the per-frame trace. */
struct GuardFrame {
    bool  guardOff;                             /* the licence mode off: the guard does nothing */
    float speed;                                /* m/s */
    float slip;                                 /* the body slip angle, rad */
    int   mask[kAheadCount];                    /* the wheels out at each time ahead (bits FL FR RL RR; -1 none
                                                   probed: under 1 m/s) */
    int   hit;                                  /* the nearest time ahead with two or more out (-1: none) */
    float act;                                  /* how hard the guard acts (0..1) */
    int   side;                                 /* > 0: the wheels come out on the left */
    int   off;                                  /* the wheels already off the course */
    float thrIn, brkIn;                         /* the computer's throttle and brake */
    float cap;                                  /* the slalom path's or the gold path's speed cap, m/s (0: none) */
    bool  capOn;                                /* on the slalom path: its speeds stood for the line's */
    bool  goldOn;                               /* the gold path's speeds stood for the computer's */
    bool  slideCut;                             /* the brake capped for a slide */
    bool  offCut;                               /* the throttle capped with wheels off */
    bool  grassKept;                            /* wheels off on a grass stretch: the throttle not capped */
    int   mark;                                 /* the gold path's marks on the car's stretch */
    bool  kerbOnly;                             /* wheels out ahead on a kerb stretch: no brake added */
    bool  dirtLift;                             /* the throttle capped for a slide on dirt */
    bool  lineOn;                               /* a dirt line's speeds stood for the computer's */
    bool  lineSteer;                            /* a dirt line's steering stood for the computer's */
    bool  pointOn;                              /* a point line's speeds stood for the gold path's */
    bool  grassThr;                             /* wheels off, slow, the nose to the course: kGrassThrottle */
    bool  launch;                               /* the manual box put the clutch in */
    bool  upshift;                              /* the manual box shifted up */
};

/* The test build's per-frame trace: GT3PC_LICENSE_FRAMES set (not "0")
 * logs every frame the guard runs while the autopilot drives a test ("PC:
 * autopilot: frame <n> ..."): the course distance, the speed, the car's
 * offset from the racing line (left: +), the wheels out at 0.4, 0.8 and
 * 1.2 s ahead (FL FR RL RR, 1 out) and the nearest time with two or more,
 * the road's attr under each wheel now (-1 off the road), the wheels off
 * the course, and what the guard did (ahead: the throttle cut and the brake
 * for the wheels ahead; slide: the brake capped; offthr: the throttle
 * capped with wheels off; grass: the wheels off on a grass-on-purpose
 * stretch, the throttle not capped; kerb: no brake for the wheels ahead on a kerb
 * stretch; dirtlift: the throttle capped for a slide on dirt; path: the
 * slalom path's speeds; gold: the gold path's speeds; line: a dirt line's
 * speeds; linesteer: a dirt line's steering; point: a point line's speeds;
 * grassthr: wheels off, kGrassThrottle; launch and upshift: the manual box's;
 * steer: the steering offset) with the inputs before and after it, the gold
 * path's marks on the car's stretch ("mark", 0 none), the dirt line's offset
 * from the racing line at the car's course distance ("line", m, left: +;
 * "-" off any dirt line), the car's distance from its point line ("point")
 * and the car's gear, clutch state and rpm before the frame's physics. */
void frame_trace(RaceCarState *car, LicCar *l, const GuardFrame *g)
{
    const DynCarState *st = &car->st;
    const AIDriver *ai = &car->ai;
    const int n = l->frameNo++;

    /* the offset from the racing line at the car's course distance */
    bool latKnown = false;
    float lat = 0.0f;
    CourseLines *cl = car->dc->GetEnemyLineProcessorOld();
    if (cl != NULL && lines_select(cl, kRacingLine) == kRacingLine) {
        float x, y, h, nx, ny;
        const int node = line_frame(cl, l->lineNode, st->lapDistance, &x, &y, &h, &nx, &ny);

        if (node >= 0) {
            l->lineNode = node;
            lat = (st->pos[0] - x) * nx + (st->pos[1] - y) * ny;
            latKnown = true;
        }
    }
    int attr[4];
    for (int i = 0; i < 4; i++)
        attr[i] = car->contact[i].offRoad != 0 ? -1 : (int)car->contact[i].attr;
    char ahead[kAheadCount][5];
    for (int k = 0; k < kAheadCount; k++) {
        for (int i = 0; i < 4; i++)
            ahead[k][i] = g->mask[k] < 0 ? '-' : (g->mask[k] >> i & 1) != 0 ? '1' : '0';
        ahead[k][4] = '\0';
    }
    char what[96] = "";
    if (g->guardOff)
        strcpy(what, "off");
    else {
        if (g->act > 0.0f)
            strcat(what, ",ahead");
        if (g->slideCut)
            strcat(what, ",slide");
        if (g->offCut)
            strcat(what, ",offthr");
        if (g->grassKept)
            strcat(what, ",grass");
        if (g->kerbOnly)
            strcat(what, ",kerb");
        if (g->dirtLift)
            strcat(what, ",dirtlift");
        if (g->capOn)
            strcat(what, ",path");
        if (g->goldOn)
            strcat(what, ",gold");
        if (g->lineOn)
            strcat(what, ",line");
        if (g->lineSteer)
            strcat(what, ",linesteer");
        if (g->pointOn)
            strcat(what, ",point");
        if (g->grassThr)
            strcat(what, ",grassthr");
        if (g->launch)
            strcat(what, ",launch");
        if (g->upshift)
            strcat(what, ",upshift");
        if (l->steerOffset != 0.0f)
            strcat(what, ",steer");
        if (what[0] == '\0')
            strcpy(what, ",none");
        memmove(what, what + 1, strlen(what));
    }
    /* printf rounds to the current mode: the default one for the numbers */
    fpu::DefaultFpuMode fpu_guard;
    char latText[16] = "-";
    if (latKnown)
        snprintf(latText, sizeof latText, "%.2f", (double)lat);
    const char *at = g->hit == 0 ? "0.4" : g->hit == 1 ? "0.8" : g->hit == 2 ? "1.2" : "-";
    char lineText[16] = "-";
    if (in_dirt_line(l, st->lapDistance))
        snprintf(lineText, sizeof lineText, "%.2f", (double)path_offset(l, st->lapDistance));
    char pointText[16] = "-";
    if (l->ptOn != 0)
        snprintf(pointText, sizeof pointText, "%.2f", (double)l->ptOff);
    pclog::write("%s: frame %d %.2f m %.1f km/h lat %s ahead %s %s %s at %s attr %d %d %d %d off %d guard %s "
                 "act %.2f side %d throttle %.2f %.2f brake %.2f %.2f offset %.3f slip %.3f cap %.1f mark %d line %s "
                 "point %s gear %d clutch %d rpm %d (car %d)",
                 prefix(car), n, (double)st->lapDistance, (double)(g->speed * kMsToKmh), latText, ahead[0],
                 ahead[1], ahead[2], at, attr[0], attr[1], attr[2], attr[3], g->off, what, (double)g->act, g->side,
                 (double)g->thrIn, (double)ai->throttle, (double)g->brkIn, (double)ai->brake,
                 (double)l->steerOffset, (double)g->slip, (double)(g->cap * kMsToKmh), g->mark, lineText, pointText,
                 (int)st->gear, (int)st->clutchState, (int)st->rpm, (int)st->carIndex);
}
#endif

/* The test's parameters as the log's "license params" line. */
void log_params(RaceCarState *car, const LicCar *l, const char *source)
{
    /* printf rounds to the current mode too: in the game's round-toward-zero
     * a 0.88f would print as 0.879, not the value that was passed. */
    fpu::DefaultFpuMode fpu_guard;
    pclog::write("%s: license params %s lat %.3f clear %.3f aim %.3f brake %.3f corner %.3f carry %.3f off %d "
                 "step %d source %s (car %d)",
                 prefix(car), l->ctx.race != NULL ? l->ctx.race : "-", (double)l->par.lat, (double)l->par.clear,
                 (double)l->par.aim, (double)l->par.brake, (double)l->par.corner, (double)l->par.carry,
                 l->par.off ? 1 : 0, l->par.step, source, (int)car->st.carIndex);
}

/* The test's parameters: the table's entry for its race code or the
 * defaults, under the test build's channel. */
void read_params(RaceCarState *car, LicCar *l)
{
    const char *source = "default";

    l->par = kDefaultParams;
    for (const ParamEntry *e = kParamTable; e->race != NULL; e++)
        if (l->ctx.race != NULL && strcmp(e->race, l->ctx.race) == 0) {
            l->par = e->p;
            source = "table";
            break;
        }
#ifdef GT3PC_LICENSE_TUNING
    if (read_test_params(&l->par))
        source = "test";
#endif
    log_params(car, l, source);
}

/* [Autopilot] LicenseGoldPath=on (gt3pc.ini; off by default). */
bool gold_key()
{
    char v[16];

    GetPrivateProfileStringA("Autopilot", "LicenseGoldPath", "off", v, sizeof v, paths::ini_path().c_str());
    return strcasecmp(v, "on") == 0 || strcmp(v, "1") == 0;
}

#ifdef GT3PC_LICENSE_TUNING
/* The test build's table: "<scale> <m> <km/h> <offset> <gear> <mark> ..."
 * into *pts (at most kGoldMax, course distances rising); the count, or -1
 * when it is not one.  Read in the default FPU mode (see read_test_params). */
int read_test_gold(const char *s, float *scale, GoldPoint *pts)
{
    fpu::DefaultFpuMode fpu_guard;
    float v[1 + 5 * kGoldMax];
    int n = 0;

    for (;;) {
        char *end;
        const double x = strtod(s, &end);

        if (end == s)
            break;
        if (n == (int)(sizeof v / sizeof v[0]))
            return -1;
        v[n++] = (float)x;
        s = end;
    }
    while (*s == ' ' || *s == '\t' || *s == '\n')
        s++;
    if (*s != '\0' || n < 6 || (n - 1) % 5 != 0)
        return -1;
    *scale = v[0];
    const int count = (n - 1) / 5;
    for (int i = 0; i < count; i++) {
        const float *q = &v[1 + 5 * i];

        pts[i].at = q[0];
        pts[i].kmh = q[1];
        pts[i].off = q[2];
        pts[i].gear = (int)q[3];
        pts[i].mark = (int)q[4];
        if (i > 0 && pts[i].at <= pts[i - 1].at)
            return -1;
    }
    return count;
}
#endif

/* The gold path: on by the key (or the test build's channel) for a test
 * with a table; one whose licence mode is off drives in it then.  For that
 * one, and for a table that marks a human braking point, the safe profile's
 * braking margin is kGoldBrakeScale while the gold path is on, the
 * parameters logged again with the source "gold". */
void read_gold(RaceCarState *car, LicCar *l)
{
    const char *race = l->ctx.race != NULL ? l->ctx.race : "-";
    const char *source = "key";
    bool on = gold_key();
    float scale = 1.0f;
    const GoldTable *t = NULL;

    l->gold = false;
    l->goldCount = 0;
    for (const GoldTable *e = kGoldTable; e->race != NULL; e++)
        if (strcmp(e->race, race) == 0) {
            t = e;
            break;
        }
    if (t != NULL) {
        scale = t->scale;
        l->goldCount = t->count < kGoldMax ? t->count : kGoldMax;
        for (int i = 0; i < l->goldCount; i++)
            l->goldPt[i] = t->points[i];
    }
#ifdef GT3PC_LICENSE_TUNING
    if (const char *s = getenv("GT3PC_LICENSE_GOLD")) {
        source = "test";
        if (strcmp(s, "off") == 0 || strcmp(s, "0") == 0)
            on = false;
        else if (strcmp(s, "on") == 0 || strcmp(s, "1") == 0)
            on = true;
        else {
            float ts;
            const int n = read_test_gold(s, &ts, l->goldPt);

            on = n > 0;
            if (n > 0) {
                scale = ts;
                l->goldCount = n;
                race = "test";
            } else {
                l->goldCount = 0;
                pclog::write("PC: autopilot: gold path: GT3PC_LICENSE_GOLD not read (\"%s\")", s);
            }
        }
    }
#endif
    for (int i = 0; i < l->goldCount; i++)
        l->goldV[i] = l->goldPt[i].kmh / kMsToKmh * scale;
    /* a test whose licence mode is off drives in it with the gold path on */
    const bool licenceOn = on && l->goldCount > 0 && l->par.off;
    if (licenceOn)
        l->par.off = false;
    l->gold = on && l->goldCount > 0 && !l->par.off;
    l->goldDecel = kGoldDecel;
    /* the braking at the reference: no margin over the computer's own */
    bool brakeMark = false;
    for (int i = 0; i < l->goldCount; i++)
        if ((l->goldPt[i].mark & kGoldMarkBrake) != 0)
            brakeMark = true;
    if (l->gold && (licenceOn || brakeMark)) {
        l->par.brake = kGoldBrakeScale;
        log_params(car, l, "gold");
    }
    fpu::DefaultFpuMode fpu_guard;
    pclog::write("%s: gold path %s %s (car %d: key or channel %s, source %s, table %s, %d points, scale %.3f%s)",
                 prefix(car), l->ctx.race != NULL ? l->ctx.race : "-", l->gold ? "on" : "off",
                 (int)car->st.carIndex, on ? "on" : "off", source, l->goldCount > 0 ? race : "none", l->goldCount,
                 (double)scale, licenceOn ? ", the licence mode on for it" : "");
    for (int i = 0; l->gold && i < l->goldCount; i++) {
        const GoldPoint *p = &l->goldPt[i];

        pclog::write("%s: gold path point %d at %.2f m: %.1f km/h (target %.1f), offset %+.2f m, gear %d, mark %d "
                     "(car %d)",
                     prefix(car), i, (double)p->at, (double)p->kmh, (double)(l->goldV[i] * kMsToKmh),
                     (double)p->off, p->gear, p->mark, (int)car->st.carIndex);
    }
}

void log_guard(RaceCarState *car, LicCar *l)
{
    if (l->logged)
        return;
    l->logged = true;
    pclog::write("%s: run to %.2f m (car %d)", prefix(car), (double)car->st.lapDistance, (int)car->st.carIndex);
    for (int i = 0; i < l->pylonCount; i++)
        if (l->pylonNear[i] < 20.0f)
            pclog::write("%s: pylon %d passed: the car's centre %.2f m from it at %.2f m (car %d)", prefix(car), i,
                         (double)l->pylonNear[i], (double)l->pylonNearAt[i], (int)car->st.carIndex);
    if (l->gold)
        pclog::write("%s: gold path: %d points passed, largest difference %.1f km/h at point %d, deceleration %.2f "
                     "m/s^2, aim moved %d frames (car %d)",
                     prefix(car), l->goldPassed, l->goldPassed > 0 ? (double)l->goldWorst : -1.0,
                     l->goldPassed > 0 ? l->goldWorstAt : -1, (double)l->goldDecel, l->goldAim,
                     (int)car->st.carIndex);
    if (l->gold)
        pclog::write("%s: point line speeds %d frames, grass throttle %d frames (car %d)", prefix(car), l->ptFrames,
                     l->grassFrames, (int)car->st.carIndex);
    if (l->gold)
        pclog::write("%s: manual box launch %d frames, upshifts %d (car %d)", prefix(car), l->boxLaunch, l->boxShifts,
                     (int)car->st.carIndex);
    if (l->gold)
        pclog::write("%s: gold path lift %d frames (car %d)", prefix(car), l->liftFrames, (int)car->st.carIndex);
    pclog::write("%s: guard %d %.1f (car %d: frames it acted on, its lowest km/h then)", prefix(car), l->acted,
                 l->acted > 0 ? (double)(l->minSpeed * kMsToKmh) : -1.0, (int)car->st.carIndex);
    pclog::write("%s: slalom path aim %d (car %d: frames the aim was on the slalom path)", prefix(car),
                 l->aimTotal, (int)car->st.carIndex);
    pclog::write("%s: corner cap %d %.1f (car %d: frames it braked on, its lowest cap then, km/h)", prefix(car),
                 l->capActed, l->capActed > 0 ? (double)(l->capMin * kMsToKmh) : -1.0, (int)car->st.carIndex);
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

/* A chord (ax, ay) -> (bx, by) of the plane (world x, y) against the
 * course's solid walls, as the car boxes meet them (T376: a wall vertex and
 * the next one on its polyline; crossed from its outer side to its inner
 * one; a non-solid wall ignored). */
struct WallProbe {
    float ax, ay, bx, by;
    bool  crossed;
};

void wall_probe_cb(const WallSeg *w, void *ctx)
{
    WallProbe *p = (WallProbe *)ctx;

    if (p->crossed || (w->flags & WALL_SOFT) != 0)
        return;
    const WallSeg *n = w + 1;
    if (w->link < 0)
        n += w->link;
    const float wx = w->x, wy = -w->z;
    const float sx = n->x - wx, sy = -n->z - wy;
    const float s0 = sx * (p->ay - wy) - sy * (p->ax - wx);    /* > 0: outside */
    const float s1 = sx * (p->by - wy) - sy * (p->bx - wx);
    if (!(s0 > 0.0f && s1 < 0.0f))
        return;
    /* within the segment: its ends on either side of the chord */
    const float cx = p->bx - p->ax, cy = p->by - p->ay;
    const float e0 = cx * (wy - p->ay) - cy * (wx - p->ax);
    const float e1 = cx * (-n->z - p->ay) - cy * (n->x - p->ax);
    if ((e0 > 0.0f && e1 > 0.0f) || (e0 < 0.0f && e1 < 0.0f))
        return;
    p->crossed = true;
}

/* The chord from (ax, ay) to (bx, by) crosses a solid wall (the walls
 * listed for the course's sector hint and its neighbours). */
bool wall_crossed(RaceCourse *course, int sector, float ax, float ay, float bx, float by)
{
    WallProbe p = { ax, ay, bx, by, false };

    course->forEachPoint(wall_probe_cb, &p, sector, ax < bx ? ax : bx, -(ay > by ? ay : by), ax > bx ? ax : bx,
                         -(ay < by ? ay : by));
    return p.crossed;
}

/* The wheels (bits 0..3: FL FR RL RR) off the course t s ahead along the
 * car's arc: its speed, its velocity's heading and that heading's turn rate
 * kept.  `walls': a wheel whose path there, or the body's side beyond it,
 * crosses a solid wall counts as out too. */
int wheels_out(RaceCarState *car, const LicCar *l, float t, float speed, float heading, float turn, bool surface,
               bool walls)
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
        if (walls && (out & 1 << i) == 0) {
            const int hint = car->contact[i].sector;
            const float nx = st->pos[0] + w->offX, ny = st->pos[1] + w->offY;

            if (wall_crossed(car->course, hint, nx, ny, x, y)
                || wall_crossed(car->course, hint, x, y, st->pos[0] + dx + ox * ca - oy * sa,
                                st->pos[1] + dy + ox * sa + oy * ca))
                out |= 1 << i;
        }
        /* a pylon: an obstacle as the road's edge is */
        for (int j = 0; j < l->pylonCount && (out & 1 << i) == 0; j++) {
            const Pylon *p = &l->pylon[j];
            const float px = p->x - x, py = p->y - y;

            if (fabsf(p->at - st->lapDistance) < kPylonNear && px * px + py * py < p->radius * p->radius)
                out |= 1 << i;
        }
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

/* The slalom path's offset across the racing line at course distance d
 * (m, left: +; 0 outside its stretches). */
float path_offset(const LicCar *l, float d)
{
    for (int k = 0; k < l->segCount; k++) {
        const PathSeg *g = &l->seg[k];
        const float u = (d - g->from) / kPathStep;

        if (u < 0.0f || u > (float)(g->count - 1))
            continue;
        int i = (int)u;
        if (i >= g->count - 1)
            i = g->count - 2;
        const float f = u - (float)i;
        return l->pathOff[g->first + i] * (1.0f - f) + l->pathOff[g->first + i + 1] * f;
    }
    return 0.0f;
}

/* Course distance d within a stretch of the slalom path. */
bool in_path(const LicCar *l, float d)
{
    for (int k = 0; k < l->segCount; k++) {
        const PathSeg *g = &l->seg[k];

        if (d >= g->from && d <= g->from + (g->count - 1) * kPathStep)
            return true;
    }
    return false;
}

/* Course distance d within a dirt line (kGoldMarkDirtLine). */
bool in_dirt_line(const LicCar *l, float d)
{
    for (int k = 0; k < l->segCount; k++) {
        const PathSeg *g = &l->seg[k];

        if (g->dirt && d >= g->from && d <= g->from + (g->count - 1) * kPathStep)
            return true;
    }
    return false;
}

/* The racing line's point at course distance d and its left (unit), from
 * node `hint'; -1 without it, else the node. */
int line_frame(CourseLines *cl, int hint, float d, float *x, float *y, float *h, float *nx, float *ny)
{
    float x1, y1, h1;
    const int node = line_point_at(cl, kRacingLine, hint, d, x, y, h);

    if (node < 0 || line_point_at(cl, kRacingLine, node, d + 1.0f, &x1, &y1, &h1) < 0)
        return -1;
    float tx = x1 - *x, ty = y1 - *y;
    const float tl = sqrtf(tx * tx + ty * ty);
    if (tl < 1e-4f)
        return -1;
    *nx = -ty / tl;
    *ny = tx / tl;
    return node;
}

/* The computer's throttle and brake held to a corner cap (m/s; 0: none):
 * full throttle up to kCapBand under it, eased to 0 at it, over it the brake
 * (kCapBrakeGain per m/s, at least kCapBrakeMin); true while it brakes. */
bool hold_cap(AIDriver *ai, float speed, float cap)
{
    if (cap == 0.0f || speed < cap - kCapBand) {
        ai->throttle = 1.0f;
        ai->brake = 0.0f;
        return false;
    }
    if (speed > cap) {
        float b = (speed - cap) * kCapBrakeGain;

        if (b < kCapBrakeMin)
            b = kCapBrakeMin;
        if (b > 1.0f)
            b = 1.0f;
        ai->throttle = 0.0f;
        ai->brake = b;
        return true;
    }
    ai->throttle = (cap - speed) / kCapBand;
    ai->brake = 0.0f;
    return false;
}

/* The corner cap (m/s; 0: none) of a car at course distance d: the slalom
 * path's points ahead and the braking to each. */
float corner_cap(const LicCar *l, float d)
{
    float cap = 0.0f;

    for (int k = 0; k < l->segCount; k++) {
        const PathSeg *g = &l->seg[k];

        for (int i = 0; i < g->count; i++) {
            const float ahead = g->from + i * kPathStep - d;
            const float v = l->pathSpeed[g->first + i];

            if (ahead < 0.0f || v <= 0.0f)
                continue;
            if (ahead > kCapReach)
                break;
            const float c = sqrtf(v * v + 2.0f * kCapDecel * ahead);
            if (cap == 0.0f || c < cap)
                cap = c;
        }
    }
    return cap;
}

/* The gold path's point at or before course distance d within its table
 * (-1: before the first point or past the last). */
int gold_segment(const LicCar *l, float d)
{
    const int n = l->goldCount;

    if (n == 0 || d < l->goldPt[0].at || d > l->goldPt[n - 1].at)
        return -1;
    int i = 0;
    while (i + 1 < n && d >= l->goldPt[i + 1].at)
        i++;
    return i;
}

/* The gold path's cap at course distance d (m/s; -1: none): the target
 * there (the higher of the two points' speeds: rising, the car speeds up
 * to the next one's; falling, it holds the last one's until the braking)
 * and the braking to each point ahead within kGoldReach m (the next lap's
 * too), none while the car is short of the human's braking point
 * (kGoldMarkBrake) at or before that point - with no other cap, kGoldOpen
 * there; *curve set when a point's braking sets it. */
float gold_cap(const LicCar *l, float d, bool *curve)
{
    const int n = l->goldCount;
    const int i = gold_segment(l, d);
    float cap = -1.0f;
    bool held = false;
    int brakeAt = -1;                           /* the last point marked kGoldMarkBrake at or before j */

    *curve = false;
    if (i >= 0 && i + 1 < n && l->goldV[i] > 0.0f && l->goldV[i + 1] > 0.0f) {
        cap = l->goldV[i] > l->goldV[i + 1] ? l->goldV[i] : l->goldV[i + 1];
    }
    const float a = kGoldDecelShare * l->goldDecel;
    for (int j = 0; j < n; j++) {
        float ahead = l->goldPt[j].at - d;

        if ((l->goldPt[j].mark & kGoldMarkBrake) != 0)
            brakeAt = j;
        if (l->goldV[j] <= 0.0f)
            continue;                           /* a point that holds no speed */
        if (ahead <= 0.0f && l->ctx.length > 0.0f)
            ahead += l->ctx.length;
        if (ahead <= 0.0f || ahead > kGoldReach)
            continue;
        if (brakeAt >= 0 && ahead - (l->goldPt[j].at - l->goldPt[brakeAt].at) > 0.0f) {
            held = true;                        /* short of its braking point: no braking toward it yet */
            continue;
        }
        const float c = sqrtf(l->goldV[j] * l->goldV[j] + 2.0f * a * ahead);
        if (cap < 0.0f || c < cap) {
            cap = c;
            *curve = true;
        }
    }
    if (held && cap < 0.0f)
        cap = kGoldOpen;
    return cap;
}

/* The gold path's marks at course distance d: its stretch's point's (0
 * without the gold path, before its first point or past its last). */
int gold_mark(const LicCar *l, float d)
{
    if (!l->gold)
        return kGoldMarkNone;
    const int i = gold_segment(l, d);

    return i >= 0 && i + 1 < l->goldCount ? l->goldPt[i].mark : kGoldMarkNone;
}

/* The gold path's offset from the racing line at course distance d (m,
 * left: +), between its points. */
float gold_offset(const LicCar *l, float d)
{
    const int i = gold_segment(l, d);

    if (i < 0)
        return 0.0f;
    if (i + 1 >= l->goldCount)
        return l->goldPt[i].off;
    const float f = (d - l->goldPt[i].at) / (l->goldPt[i + 1].at - l->goldPt[i].at);
    return l->goldPt[i].off + (l->goldPt[i + 1].off - l->goldPt[i].off) * f;
}

/* The gold points the car passed since the last frame, logged against
 * their targets (a new lap starts them again). */
void gold_points(RaceCarState *car, LicCar *l, float speed)
{
    const DynCarState *st = &car->st;
    const float d = st->lapDistance;

    if (l->goldLastD >= 0.0f && l->ctx.length > 0.0f && d < l->goldLastD - 0.5f * l->ctx.length)
        l->goldNext = 0;
    l->goldLastD = d;
    while (l->goldNext < l->goldCount && d >= l->goldPt[l->goldNext].at) {
        const int i = l->goldNext++;
        const float kmh = speed * kMsToKmh, target = l->goldV[i] * kMsToKmh;
        float lat = 0.0f;
        bool latKnown = false;
        CourseLines *cl = car->dc->GetEnemyLineProcessorOld();

        if (cl != NULL && lines_select(cl, kRacingLine) == kRacingLine) {
            float x, y, h, nx, ny;
            const int node = line_frame(cl, l->goldNode, d, &x, &y, &h, &nx, &ny);

            if (node >= 0) {
                l->goldNode = node;
                lat = (st->pos[0] - x) * nx + (st->pos[1] - y) * ny;
                latKnown = true;
            }
        }
        /* a point that holds no speed is logged, not counted */
        if (target > 0.0f) {
            if (l->goldPassed == 0 || fabsf(kmh - target) > l->goldWorst) {
                l->goldWorst = fabsf(kmh - target);
                l->goldWorstAt = i;
            }
            l->goldPassed++;
        }
        fpu::DefaultFpuMode fpu_guard;
        char latText[16] = "-";
        if (latKnown)
            snprintf(latText, sizeof latText, "%+.2f", (double)lat);
        pclog::write("%s: gold point %d at %.2f m: %.1f km/h, target %.1f km/h (%+.1f), offset %s m, target %+.2f m "
                     "(car %d, %.2f m, deceleration %.2f m/s^2)",
                     prefix(car), i, (double)l->goldPt[i].at, (double)kmh, (double)target, (double)(kmh - target),
                     latText, (double)l->goldPt[i].off, (int)st->carIndex, (double)d, (double)l->goldDecel);
    }
}

/* The first frame the gold path or the computer brakes (brk, before the
 * guard's wheels-out braking) near each point marked kGoldMarkBrake (from
 * kGoldBrakeLook m before it to kGoldBrakeLook m past it), logged once per
 * point and run against the point's metre, with the brake the car got. */
void gold_brake_seen(RaceCarState *car, LicCar *l, float speed, float brk)
{
    const AIDriver *ai = &car->ai;
    const float d = car->st.lapDistance;

    if (brk <= 0.0f)
        return;
    for (int k = 0; k < l->goldCount && k < kGoldMax; k++) {
        const GoldPoint *p = &l->goldPt[k];

        if ((p->mark & kGoldMarkBrake) == 0 || l->goldBrakeSeen[k] || d < p->at - kGoldBrakeLook
            || d > p->at + kGoldBrakeLook)
            continue;
        l->goldBrakeSeen[k] = true;
        fpu::DefaultFpuMode fpu_guard;
        pclog::write("%s: gold brake point %d at %.2f m: first brake at %.2f m (%+.2f m), %.1f km/h, brake %.2f "
                     "asked, %.2f given, throttle %.2f (car %d)",
                     prefix(car), k, (double)p->at, (double)d, (double)(d - p->at), (double)(speed * kMsToKmh),
                     (double)brk, (double)ai->brake, (double)ai->throttle, (int)car->st.carIndex);
    }
}

/* The road across the racing line at (x, y, h) along its left (nx, ny),
 * probed every kPathProbe m up to kPathWide m each side: its run of the
 * course's surface through the line's point (or the nearest one when the
 * line is off it there), *right .. *left m (left: +); 0 .. 0 without any. */
void road_across(RaceCourse *course, float x, float y, float h, float nx, float ny, float *right, float *left)
{
    constexpr int kHalf = (int)(kPathWide / kPathProbe);
    bool on[2 * kHalf + 1];
    int sector = -1;

    for (int k = -kHalf; k <= kHalf; k++) {
        const float o = k * kPathProbe;

        on[k + kHalf] = !point_out(course, &sector, x + o * nx, y + o * ny, h, true);
    }
    int c = -1;
    for (int k = 0; k <= kHalf && c < 0; k++) {
        if (on[kHalf + k])
            c = kHalf + k;
        else if (on[kHalf - k])
            c = kHalf - k;
    }
    *right = *left = 0.0f;
    if (c < 0)
        return;
    int a = c, b = c;
    while (a > 0 && on[a - 1])
        a--;
    while (b < 2 * kHalf && on[b + 1])
        b++;
    *right = (a - kHalf) * kPathProbe;
    *left = (b - kHalf) * kPathProbe;
}

/* The signed curvature (1/m, left: +) of the circle through three points. */
double curvature3(double x0, double y0, double x1, double y1, double x2, double y2)
{
    const double ax = x1 - x0, ay = y1 - y0, bx = x2 - x1, by = y2 - y1, cx = x2 - x0, cy = y2 - y0;
    const double abc = sqrt((ax * ax + ay * ay) * (bx * bx + by * by) * (cx * cx + cy * cy));

    return abc > 1e-9 ? 2.0 * (ax * by - ay * bx) / abc : 0.0;
}

/* The least curved way through a corridor: n stations of the racing line
 * (lx, ly; their left nx, ny), each with its offsets lo .. hi across it;
 * o (m, left: +) from 0 at both ends.  Every kPathStride stations at
 * first, then every half as many down to every one, each station is moved
 * (kPathPasses passes) to the curvature between its neighbours' (each
 * through its own neighbours), weighted by the distances to them, held in
 * the corridor; the stations between are laid on a straight line before
 * the finer passes. */
void straighten(int n, const float *lx, const float *ly, const float *nx, const float *ny, const float *lo,
                const float *hi, float *out)
{
    static double o[kPathMax], px[kPathMax], py[kPathMax];
    const double x0 = lx[0], y0 = ly[0];               /* near the origin: the curvature's differences */

    for (int i = 0; i < n; i++) {
        o[i] = 0.0 < lo[i] ? lo[i] : 0.0 > hi[i] ? hi[i] : 0.0;
        px[i] = lx[i] - x0;
        py[i] = ly[i] - y0;
    }
    o[0] = o[n - 1] = 0.0;
#define PT_X(i, t) (px[i] + nx[i] * (t))
#define PT_Y(i, t) (py[i] + ny[i] * (t))
    for (int s = kPathStride; s >= 1; s /= 2) {
        for (int pass = 0; pass < kPathPasses; pass++) {
            for (int i = s; i <= n - 1 - s; i += s) {
                const int a = i - s, b = i + s;
                const double ax = PT_X(a, o[a]), ay = PT_Y(a, o[a]), bx = PT_X(b, o[b]), by = PT_Y(b, o[b]);
                const double ix = PT_X(i, o[i]), iy = PT_Y(i, o[i]);
                const int aa = a - s, bb = b + s;
                const double c0 = aa >= 0 ? curvature3(PT_X(aa, o[aa]), PT_Y(aa, o[aa]), ax, ay, ix, iy) : 0.0;
                const double c1 = bb <= n - 1 ? curvature3(ix, iy, bx, by, PT_X(bb, o[bb]), PT_Y(bb, o[bb])) : 0.0;
                const double la = sqrt((ix - ax) * (ix - ax) + (iy - ay) * (iy - ay));
                const double lb = sqrt((ix - bx) * (ix - bx) + (iy - by) * (iy - by));
                const double target = la + lb > 1e-9 ? (lb * c0 + la * c1) / (la + lb) : 0.0;
                /* onto the chord a .. b, then across by the curvature wanted */
                const double dx = bx - ax, dy = by - ay;
                const double den = nx[i] * dy - ny[i] * dx;
                double t = o[i];
                if (fabs(den) > 1e-9)
                    t = ((ax - px[i]) * dy - (ay - py[i]) * dx) / den;
                const double del = 1e-3;
                const double dk = curvature3(ax, ay, PT_X(i, t + del), PT_Y(i, t + del), bx, by) / del;
                if (fabs(dk) > 1e-9)
                    t += target / dk;
                if (t < lo[i])
                    t = lo[i];
                if (t > hi[i])
                    t = hi[i];
                o[i] = t;
            }
        }
        if (s > 1)
            for (int i = 0; i + s <= n - 1; i += s)
                for (int j = 1; j < s; j++)
                    o[i + j] = o[i] + (o[i + s] - o[i]) * j / (double)s;
    }
#undef PT_X
#undef PT_Y
    for (int i = 0; i < n; i++)
        out[i] = (float)o[i];
}

/* The slalom path over the stretch of course distances [from, to]: its
 * corridor (the road less the edge, the pylons' sides) and the least
 * curved way through it; with `dirt' set, a dirt line (kGoldMarkDirtLine):
 * the road less kDirtLineEdge, its speeds at kDirtLineLat. */
void build_path(RaceCarState *car, LicCar *l, CourseLines *cl, float from, float to, bool dirt = false)
{
    const float edge = dirt ? kDirtLineEdge : kPathEdge;
    const float lat = dirt ? kDirtLineLat : l->par.lat;
    const char *what = dirt ? "dirt line" : "slalom path";
    static float lx[kPathMax], ly[kPathMax], nx[kPathMax], ny[kPathMax], lo[kPathMax], hi[kPathMax];
    RaceCourse *course = car->course;
    const int first = l->segCount > 0 ? l->seg[l->segCount - 1].first + l->seg[l->segCount - 1].count : 0;
    int n = (int)((to - from) / kPathStep) + 1;

    if (l->segCount >= kPathSegs || n < 8)
        return;
    if (first + n > kPathMax)
        n = kPathMax - first;
    if (n < 8)
        return;
    int hint = 0;
    for (int i = 0; i < n; i++) {
        float h, r, lf;
        const int node = line_frame(cl, hint, from + i * kPathStep, &lx[i], &ly[i], &h, &nx[i], &ny[i]);

        if (node < 0) {
            pclog::write("%s: %s: no racing line at %.1f m (car %d)", prefix(car), what,
                         (double)(from + i * kPathStep), (int)car->st.carIndex);
            return;
        }
        hint = node;
        road_across(course, lx[i], ly[i], h, nx[i], ny[i], &r, &lf);
        lo[i] = r + edge;
        hi[i] = lf - edge;
        if (lo[i] > hi[i])
            lo[i] = hi[i] = (lo[i] + hi[i]) * 0.5f;
    }
    /* the pylons: kept on the racing line's side (or the side with room) */
    int pylons = 0;
    for (int j = 0; j < l->pylonCount; j++) {
        const Pylon *p = &l->pylon[j];

        if (!p->slalom || p->at < from || p->at > to)
            continue;
        pylons++;
        const float c = l->par.clear;
        const int i0 = (int)ceilf((p->at - kPathPylonLong - from) / kPathStep);
        const int i1 = (int)floorf((p->at + kPathPylonLong - from) / kPathStep);
        int im = (int)lroundf((p->at - from) / kPathStep);
        if (im < 0)
            im = 0;
        if (im > n - 1)
            im = n - 1;
        const float l0 = lo[im] > p->off + c ? lo[im] : p->off + c;     /* its left */
        const float r1 = hi[im] < p->off - c ? hi[im] : p->off - c;     /* its right */
        bool left;
        if (l0 <= hi[im] && r1 >= lo[im])
            left = p->off < 0.0f;
        else
            left = hi[im] - l0 >= r1 - lo[im];
        for (int i = i0 < 1 ? 1 : i0; i <= i1 && i < n - 1; i++) {
            if (left) {
                if (lo[i] < p->off + c)
                    lo[i] = p->off + c;
                if (hi[i] < lo[i])
                    hi[i] = lo[i];
            } else {
                if (hi[i] > p->off - c)
                    hi[i] = p->off - c;
                if (lo[i] > hi[i])
                    lo[i] = hi[i];
            }
        }
    }
    float *o = &l->pathOff[first];
    straighten(n, lx, ly, nx, ny, lo, hi, o);
    /* the corner cap's speeds: the path's curvature */
    for (int i = 0; i < n; i++) {
        const int a = i - kCapSpan < 0 ? 0 : i - kCapSpan;
        const int b = i + kCapSpan > n - 1 ? n - 1 : i + kCapSpan;
        const float pax = lx[a] + nx[a] * o[a], pay = ly[a] + ny[a] * o[a];
        const float pix = lx[i] + nx[i] * o[i], piy = ly[i] + ny[i] * o[i];
        const float pbx = lx[b] + nx[b] * o[b], pby = ly[b] + ny[b] * o[b];
        const float ax = pix - pax, ay = piy - pay, bx = pbx - pix, by = pby - piy, cx = pbx - pax, cy = pby - pay;
        const float abc = sqrtf((ax * ax + ay * ay) * (bx * bx + by * by) * (cx * cx + cy * cy));
        const float k = abc > 1e-3f ? 2.0f * fabsf(ax * by - ay * bx) / abc : 0.0f;    /* Menger, 1/m */

        l->pathSpeed[first + i] = k > 1e-4f ? sqrtf(lat / k) : 0.0f;
    }
    PathSeg *g = &l->seg[l->segCount++];
    g->from = from;
    g->first = first;
    g->count = n;
    g->dirt = dirt;
    float most = 0.0f, slow = 0.0f;
    for (int i = 0; i < n; i++) {
        if (fabsf(o[i]) > fabsf(most))
            most = o[i];
        const float v = l->pathSpeed[first + i];
        if (v > 0.0f && (slow == 0.0f || v < slow))
            slow = v;
    }
    pclog::write("%s: %s %.1f .. %.1f m (car %d: %d pylons on or by the road, %d points, the farthest %+.2f m "
                 "from the racing line, its slowest corner %.1f km/h)",
                 prefix(car), what, (double)from, (double)(from + (n - 1) * kPathStep), (int)car->st.carIndex, pylons,
                 n,
                 (double)most, (double)(slow * kMsToKmh));
}

/* The pylons (the runway's objects) against the racing line: for each the
 * line's point nearest to it (the line walked every kBoxStep m over the
 * lap), its course distance, the pylon's offset from the line there (left
 * of the line's direction: +), the road across the line there; then the
 * slalom path round those on or by the road. */
void scan_pylons(RaceCarState *car, LicCar *l)
{
    DynamicsConductor *dc = car->dc;
    CourseLines *cl = dc->GetEnemyLineProcessorOld();
    RaceCourse *course = car->course;
    CourseData *data = course != NULL ? course->data : NULL;
    Runway *runway = data != NULL ? data->runway : NULL;

    if (runway == NULL || data->objs == NULL || runway->objectCount == 0)
        return;
    if (cl->data == NULL || lines_select(cl, kRacingLine) != kRacingLine) {
        pclog::write("%s: pylons: no racing line (car %d)", prefix(car), (int)car->st.carIndex);
        return;
    }
    const int n = runway->objectCount < (u32)kMaxPylons ? (int)runway->objectCount : kMaxPylons;
    float best[kMaxPylons];
    for (int i = 0; i < n; i++) {
        const GadgetDesc *g = &runway->objects[i];
        Pylon *p = &l->pylon[i];

        p->x = g->pos.x;
        p->y = -g->pos.z;
        p->at = -1.0f;
        p->off = 0.0f;
        p->radius = RigidBodyManager::GetGadgetShape(g->shape)->radius;
        p->onRoad = false;
        p->slalom = false;
        p->road[0] = p->road[1] = 0.0f;
        best[i] = 1e30f;
    }
    const float lap = course->getLapLength();
    int hint = 0;
    float px = 0.0f, py = 0.0f;
    bool have = false;
    for (float d = 0.0f; d < lap; d += kBoxStep) {
        float x, y, h;
        const int node = line_point_at(cl, kRacingLine, hint, d, &x, &y, &h);

        if (node < 0)
            continue;
        hint = node;
        if (have) {
            float tx = x - px, ty = y - py;     /* the line's direction */
            const float tl = sqrtf(tx * tx + ty * ty);

            if (tl > 1e-4f) {
                tx /= tl;
                ty /= tl;
                for (int i = 0; i < n; i++) {
                    Pylon *p = &l->pylon[i];
                    const float rx = p->x - x, ry = p->y - y;
                    const float q = rx * rx + ry * ry;

                    if (q < best[i]) {
                        best[i] = q;
                        p->at = d;
                        p->off = tx * ry - ty * rx;
                    }
                }
            }
        }
        px = x;
        py = y;
        have = true;
    }
    l->pylonCount = n;
    for (int i = 0; i < n; i++) {
        Pylon *p = &l->pylon[i];
        float x, y, h, nx, ny;

        l->pylonNear[i] = 1e30f;
        if (p->at < 0.0f || line_frame(cl, 0, p->at, &x, &y, &h, &nx, &ny) < 0)
            continue;
        road_across(course, x, y, h, nx, ny, &p->road[0], &p->road[1]);
        p->onRoad = p->off > p->road[0] && p->off < p->road[1];
        p->slalom = p->off > p->road[0] - kPathNearRoad && p->off < p->road[1] + kPathNearRoad;
    }
    /* the stretches: the slalom's lone pylons in course order, split at
     * gaps (a stop test has none: its box stands) */
    int order[kMaxPylons], m = 0;
    for (int i = 0; i < n && l->ctx.type != 1; i++) {
        const Pylon *p = &l->pylon[i];
        bool lone = p->slalom;

        for (int j = 0; j < n && lone; j++) {
            const Pylon *q = &l->pylon[j];

            if (j != i && q->slalom && fabsf(q->at - p->at) < kPathRow && (q->off > 0.0f) == (p->off > 0.0f))
                lone = false;
        }
        if (lone) {
            int k = m++;
            while (k > 0 && l->pylon[order[k - 1]].at > l->pylon[i].at) {
                order[k] = order[k - 1];
                k--;
            }
            order[k] = i;
        }
    }
    for (int a = 0; a < m;) {
        int b = a;
        while (b + 1 < m && l->pylon[order[b + 1]].at - l->pylon[order[b]].at < kPathGap)
            b++;
        float from = l->pylon[order[a]].at - kPathBefore;
        const float to = l->pylon[order[b]].at + kPathAfter;
        if (from < car->st.lapDistance && l->pylon[order[a]].at > car->st.lapDistance)
            from = car->st.lapDistance;
        if (from < 0.0f)
            from = 0.0f;
        if (b - a + 1 >= kPathMinPylons)
            build_path(car, l, cl, from, to);
        a = b + 1;
    }
    for (int i = 0; i < n; i++) {
        const Pylon *p = &l->pylon[i];

        pclog::write("%s: pylon %d at %.2f %.2f: racing line %.2f m, off %+.2f m, %.2f m from it (car %d, "
                     "radius %.2f, road %+.2f .. %+.2f m, on the road %d, by it %d, slalom path %+.2f m)",
                     prefix(car), i, (double)p->x, (double)p->y, (double)p->at, (double)p->off,
                     (double)sqrtf(best[i]), (int)car->st.carIndex, (double)p->radius, (double)p->road[0],
                     (double)p->road[1], p->onRoad ? 1 : 0, p->slalom ? 1 : 0, (double)path_offset(l, p->at));
    }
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

/* The dirt line's steering (kGoldMarkDirtLine) toward the computer's aim
 * this frame, from the last frame's (the line's, else the computer's). */
float dirt_steer(RaceCarState *car, const LicCar *l, float speed, float slip)
{
    const DynCarState *st = &car->st;
    const AIParams *p = &car->ai.params;
    const float px = l->aimX, py = l->aimY;
    const float dist2 = px * px + py * py;
    /* the arc's yaw rate, the velocity's heading as the computer's (yaw 0 along +y) */
    const float vh = atan2f(-st->vel[0], st->vel[1]);
    const float sinDir = -sinf(vh), cosDir = cosf(vh);
    const float want = dist2 > 1.0f ? speed * -2.0f * (cosDir * px - sinDir * py) / dist2 : 0.0f;
    const float peak = (CarDynamics_getTyre(&car->params, 0, st->wheel[0].surface)->peakSlipAngle
                        + CarDynamics_getTyre(&car->params, 1, st->wheel[1].surface)->peakSlipAngle) * 0.5f;
    float corr = (want - kDirtSlipYaw * slip - st->yawRate) * p->steerGain * kDirtSteerGain;
    if (corr > peak)
        corr = peak;
    if (corr < -peak)
        corr = -peak;
    float target = (st->wheel[0].velAngle + st->wheel[1].velAngle) * 0.5f + corr;
    if (target > 0.7853982f)                    /* 45 deg, as the computer's */
        target = 0.7853982f;
    if (target < -0.7853982f)
        target = -0.7853982f;
    const float from = l->lineSteered ? l->lineSteer : car->ai.steer;
    const float step = p->steerRate * car->dt;
    if (target > from + step)
        return from + step;
    if (target < from - step)
        return from - step;
    return target;
}

/* The gold path's dirt lines (kGoldMarkDirtLine): one from each point so
 * marked to the next. */
void lay_dirt_lines(RaceCarState *car, LicCar *l)
{
    CourseLines *cl = car->dc->GetEnemyLineProcessorOld();

    if (car->course == NULL || cl == NULL || cl->data == NULL || lines_select(cl, kRacingLine) != kRacingLine) {
        pclog::write("%s: dirt line: no racing line (car %d)", prefix(car), (int)car->st.carIndex);
        return;
    }
    for (int i = 0; i + 1 < l->goldCount; i++)
        if ((l->goldPt[i].mark & kGoldMarkDirtLine) != 0)
            build_path(car, l, cl, l->goldPt[i].at, l->goldPt[i + 1].at, true);
}

/* A point line (kGoldMarkPointLine) over the course distances [from, to]. */
void lay_point_line(RaceCarState *car, LicCar *l, CourseLines *cl, float from, float to)
{
    static float lx[kPointMax], ly[kPointMax], nx[kPointMax], ny[kPointMax], lo[kPointMax], hi[kPointMax], o[kPointMax];
    const int first = l->ptLines > 0 ? l->ptLine[l->ptLines - 1].first + l->ptLine[l->ptLines - 1].count : 0;
    int n = 0, hint = 0;
    float run = 0.0f, px = 0.0f, py = 0.0f;

    if (l->ptLines >= kPointLines)
        return;
    /* the racing line walked: a point every kPointStep m of its length */
    for (float d = from; d <= to && first + n < kPointMax; d += kPointWalk) {
        float x, y, h, ax, ay;
        const int node = line_frame(cl, hint, d, &x, &y, &h, &ax, &ay);

        if (node < 0) {
            pclog::write("%s: point line: no racing line at %.1f m (car %d)", prefix(car), (double)d,
                         (int)car->st.carIndex);
            return;
        }
        hint = node;
        if (n > 0)
            run += sqrtf((x - px) * (x - px) + (y - py) * (y - py));
        px = x;
        py = y;
        if (n > 0 && run < kPointStep && d + kPointWalk <= to)
            continue;
        float r, lf;
        road_across(car->course, x, y, h, ax, ay, &r, &lf);
        lx[n] = x;
        ly[n] = y;
        nx[n] = ax;
        ny[n] = ay;
        lo[n] = r + kPointEdge;
        hi[n] = lf - kPointEdge;
        if (lo[n] > hi[n])
            lo[n] = hi[n] = (lo[n] + hi[n]) * 0.5f;
        n++;
        run = 0.0f;
    }
    if (n < 2 * kPointPin + 2)
        return;
    /* its ends on the racing line, along it */
    for (int i = 0; i < kPointPin; i++)
        lo[i] = hi[i] = lo[n - 1 - i] = hi[n - 1 - i] = 0.0f;
    /* the pylons by the road: kept on the racing line's side */
    int pylons = 0;
    for (int j = 0; j < l->pylonCount; j++) {
        const Pylon *p = &l->pylon[j];
        bool counted = false;

        if (!p->slalom || p->at < from || p->at > to)
            continue;
        for (int i = 1; i < n - 1; i++) {
            const float tx = ny[i], ty = -nx[i];        /* along the line */
            const float along = (p->x - lx[i]) * tx + (p->y - ly[i]) * ty;
            const float across = (p->x - lx[i]) * nx[i] + (p->y - ly[i]) * ny[i];

            if (fabsf(along) > kPathPylonLong)
                continue;
            counted = true;
            if (across < 0.0f) {
                if (lo[i] < across + l->par.clear)
                    lo[i] = across + l->par.clear;
                if (hi[i] < lo[i])
                    hi[i] = lo[i];
            } else {
                if (hi[i] > across - l->par.clear)
                    hi[i] = across - l->par.clear;
                if (lo[i] > hi[i])
                    lo[i] = hi[i];
            }
        }
        if (counted)
            pylons++;
    }
    straighten(n, lx, ly, nx, ny, lo, hi, o);
    float *X = &l->ptX[first], *Y = &l->ptY[first], *S = &l->ptS[first], *V = &l->ptV[first];
    for (int i = 0; i < n; i++) {
        X[i] = lx[i] + nx[i] * o[i];
        Y[i] = ly[i] + ny[i] * o[i];
        const float ex = i == 0 ? 0.0f : X[i] - X[i - 1], ey = i == 0 ? 0.0f : Y[i] - Y[i - 1];
        S[i] = i == 0 ? 0.0f : S[i - 1] + sqrtf(ex * ex + ey * ey);
    }
    float most = 0.0f, slow = 0.0f;
    for (int i = 0; i < n; i++) {
        const int a = i - kPointSpan < 0 ? 0 : i - kPointSpan;
        const int b = i + kPointSpan > n - 1 ? n - 1 : i + kPointSpan;
        const float k = a < i && i < b ? fabsf((float)curvature3(X[a], Y[a], X[i], Y[i], X[b], Y[b])) : 0.0f;

        V[i] = k > 1e-4f ? sqrtf(kPointLat / k) : 0.0f;
        if (fabsf(o[i]) > fabsf(most))
            most = o[i];
        if (V[i] > 0.0f && (slow == 0.0f || V[i] < slow))
            slow = V[i];
    }
    PointLine *g = &l->ptLine[l->ptLines++];
    g->from = from;
    g->to = to;
    g->first = first;
    g->count = n;
    g->done = false;
    fpu::DefaultFpuMode fpu_guard;
    pclog::write("%s: point line %.1f .. %.1f m (car %d: %d points every %.1f m, %.1f m long, %d pylons by it, the "
                 "farthest %+.2f m from the racing line, its slowest corner %.1f km/h)",
                 prefix(car), (double)from, (double)to, (int)car->st.carIndex, n, (double)kPointStep,
                 (double)S[n - 1], pylons, (double)most, (double)(slow * kMsToKmh));
}

/* The gold path's point lines (kGoldMarkPointLine, a course that is not
 * dirt): one from each point so marked to the next. */
void lay_point_lines(RaceCarState *car, LicCar *l)
{
    CourseLines *cl = car->dc->GetEnemyLineProcessorOld();
    bool any = false;

    for (int i = 0; i + 1 < l->goldCount; i++)
        any = any || (l->goldPt[i].mark & kGoldMarkPointLine) != 0;
    if (!any)
        return;
    if (car->course == NULL || cl == NULL || cl->data == NULL || lines_select(cl, kRacingLine) != kRacingLine) {
        pclog::write("%s: point line: no racing line (car %d)", prefix(car), (int)car->st.carIndex);
        return;
    }
    for (int i = 0; i + 1 < l->goldCount; i++)
        if ((l->goldPt[i].mark & kGoldMarkPointLine) != 0)
            lay_point_line(car, l, cl, l->goldPt[i].at, l->goldPt[i + 1].at);
}

/* The car against the point lines: from the course distance of a line's
 * first point the line it follows (l->ptOn), by its position the nearest
 * point (looked for from the last one), its length along the line there
 * and its distance across; past the line's last point the line is done for
 * the run. */
void point_track(RaceCarState *car, LicCar *l)
{
    const DynCarState *st = &car->st;
    const float d = st->lapDistance;

    if (l->ptOn == 0) {
        for (int k = 0; k < l->ptLines; k++) {
            const PointLine *g = &l->ptLine[k];

            if (!g->done && d >= g->from && d < g->to) {
                l->ptOn = k + 1;
                l->ptIdx = g->first;
                break;
            }
        }
        if (l->ptOn == 0)
            return;
    }
    PointLine *g = &l->ptLine[l->ptOn - 1];
    const int end = g->first + g->count - 1;
    const float cx = st->pos[0], cy = st->pos[1];
    int best = l->ptIdx;
    float bd = 1e30f;
    for (int i = l->ptIdx - 2 < g->first ? g->first : l->ptIdx - 2; i <= end && i <= l->ptIdx + kPointSeek; i++) {
        const float e = (l->ptX[i] - cx) * (l->ptX[i] - cx) + (l->ptY[i] - cy) * (l->ptY[i] - cy);

        if (e < bd) {
            bd = e;
            best = i;
        }
    }
    l->ptIdx = best;
    /* along the segment from it (or to it, at the end) */
    const int a = best < end ? best : end - 1;
    const float sx = l->ptX[a + 1] - l->ptX[a], sy = l->ptY[a + 1] - l->ptY[a];
    const float sl = sqrtf(sx * sx + sy * sy);
    const float t = sl > 1e-4f ? ((cx - l->ptX[a]) * sx + (cy - l->ptY[a]) * sy) / sl : 0.0f;
    l->ptAt = l->ptS[a] + t;
    l->ptOff = sl > 1e-4f ? (sx * (cy - l->ptY[a]) - sy * (cx - l->ptX[a])) / sl : 0.0f;
    if (l->ptAt >= l->ptS[end] || d > g->to + kPathLookMin || d < g->from - kGoldReach) {
        g->done = true;
        l->ptOn = 0;
    }
}

/* The point lines' cap at the car (m/s; -1: none): on a line, its point's
 * speed and the braking to each point ahead within kGoldReach m; before a
 * line not yet done, the braking to its points from the course distance
 * left to its first one.  *curve set when a braking sets it. */
float point_cap(const LicCar *l, float d, bool *curve)
{
    const float a = kGoldDecelShare * l->goldDecel;
    float cap = -1.0f;

    *curve = false;
    for (int k = 0; k < l->ptLines; k++) {
        const PointLine *g = &l->ptLine[k];
        float base;
        int i0;

        if (l->ptOn == k + 1) {
            base = -l->ptAt;
            i0 = l->ptIdx;
            if (l->ptV[i0] > 0.0f && (cap < 0.0f || l->ptV[i0] < cap)) {
                cap = l->ptV[i0];
                *curve = false;
            }
            i0++;
        } else if (!g->done && d < g->from && g->from - d <= kGoldReach) {
            base = g->from - d;
            i0 = g->first;
        } else
            continue;
        for (int i = i0; i < g->first + g->count; i++) {
            const float ahead = base + l->ptS[i];

            if (ahead > kGoldReach)
                break;
            if (ahead <= 0.0f || l->ptV[i] <= 0.0f)
                continue;
            const float c = sqrtf(l->ptV[i] * l->ptV[i] + 2.0f * a * ahead);
            if (cap < 0.0f || c < cap) {
                cap = c;
                *curve = true;
            }
        }
    }
    return cap;
}

/* The aim on the point line the car follows: its point `reach' m of the
 * line ahead of the car (past its end, along its last stretch); relative to
 * the car in *dx, *dy. */
void point_aim(const RaceCarState *car, const LicCar *l, float reach, float *dx, float *dy)
{
    const PointLine *g = &l->ptLine[l->ptOn - 1];
    const int end = g->first + g->count - 1;
    const float want = l->ptAt + reach;
    int i = l->ptIdx;

    while (i < end - 1 && l->ptS[i + 1] < want)
        i++;
    const float sl = l->ptS[i + 1] - l->ptS[i];
    const float f = sl > 1e-4f ? (want - l->ptS[i]) / sl : 0.0f;
    *dx = l->ptX[i] + (l->ptX[i + 1] - l->ptX[i]) * f - car->st.pos[0];
    *dy = l->ptY[i] + (l->ptY[i + 1] - l->ptY[i]) * f - car->st.pos[1];
}

/* The manual box's launch and upshift (kGoldMarkManualBox) for this frame:
 * the clutch put in (*launch), the gear shifted up (*upshift). */
void manual_box(RaceCarState *car, LicCar *l, bool *launch, bool *upshift)
{
    DynCarState *st = &car->st;
    AIDriver *ai = &car->ai;
    const GearCalc *gc = &car->params.gear;

    if (gearbox_is_electric(gc) || gearbox_is_ratio_glide(gc))
        return;
    if (st->clutchState == CLUTCH_FREE && st->gear >= 1 && st->speedX < kBoxStanding && ai->throttle > 0.0f) {
        st->clutch = 1.0f;
        *launch = true;
        l->boxLaunch++;
    }
    if (st->clutchState == CLUTCH_LOCKED && st->gear >= 1 && st->gear < gc->gearCount && ai->throttle > kBoxThrottle
        && ai->brake <= 0.0f && st->rpm >= (int)gc->revLimit - kBoxMargin) {
        st->gear = (u8)(st->gear + 1);
        const float axleSpeed = st->engineSpeed / gc->ratio[gearbox_ratio_slot(gc, st->gear)];
        for (int axle = 0; axle < 2; axle++) {
            const float spin = gc->tyreRadius[axle] * axleSpeed;

            st->axleSpeed[axle] = axleSpeed;
            st->wheel[axle * 2].spin = spin;
            st->wheel[axle * 2 + 1].spin = spin;
        }
        ai->shiftTimer = kBoxHold;
        *upshift = true;
        l->boxShifts++;
    }
}

}  // namespace

const PcLicenseContext *pc_autopilot_license(int carIndex)
{
    if (carIndex < 0 || carIndex >= PC_RACE_CARS_MAX || !g_cars[carIndex].ctx.known)
        return NULL;
    return &g_cars[carIndex].ctx;
}

/* The human trace (pc_autopilot_license.h): GT3PC_LICENSE_HUMAN set, the
 * test build only.  "lat" is the offset from the racing line at the car's
 * course distance (m, left: +; "-" off the line's frames), steer, throttle
 * and brake the frame's input over its full scale (0x1000; steer left: +).
 * Reads the car and the course only: a replay plays as without it. */
void pc_autopilot_license_human(RaceCarState *car, const CarInput *in, int frame)
{
#ifdef GT3PC_LICENSE_TUNING
    static int hint[PC_RACE_CARS_MAX];
    const DynCarState *st = &car->st;

    if (getenv("GT3PC_LICENSE_HUMAN") == NULL || st->carIndex >= PC_RACE_CARS_MAX || car->dc == NULL)
        return;
    bool latKnown = false;
    float lat = 0.0f;
    CourseLines *cl = car->dc->GetEnemyLineProcessorOld();
    if (cl != NULL && lines_select(cl, kRacingLine) == kRacingLine) {
        float x, y, h, nx, ny;
        const int node = line_frame(cl, hint[st->carIndex], st->lapDistance, &x, &y, &h, &nx, &ny);

        if (node >= 0) {
            hint[st->carIndex] = node;
            lat = (st->pos[0] - x) * nx + (st->pos[1] - y) * ny;
            latKnown = true;
        }
    }
    const float speed = sqrtf(st->vel[0] * st->vel[0] + st->vel[1] * st->vel[1]);
    fpu::DefaultFpuMode fpu_guard;
    char latText[16] = "-";
    if (latKnown)
        snprintf(latText, sizeof latText, "%.2f", (double)lat);
    pclog::write("%s: human frame %d %.2f m %.2f km/h lat %s steer %.3f throttle %.3f brake %.3f gear %d finished %d "
                 "(car %d)",
                 prefix(car), frame, (double)st->lapDistance, (double)(speed * kMsToKmh), latText,
                 (double)in->steer / 4096.0, (double)in->throttle / 4096.0, (double)in->brake / 4096.0,
                 (int)st->gear, (int)st->finished, (int)st->carIndex);
#else
    (void)car;
    (void)in;
    (void)frame;
#endif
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
        read_params(car, l);
        read_gold(car, l);
        if (l->par.off)
            pclog::write("%s: license mode off %s (car %d: no safe profile, corner scale, slalom path, box stop or "
                         "guard; the computer drives as in a race)",
                         prefix(car), c->race, (int)car->st.carIndex);
        else {
            if (c->type == 1)
                scan_box(car, l);
            if (c->pylons > 0)
                scan_pylons(car, l);
            if (l->gold && c->dirt)
                lay_dirt_lines(car, l);
            if (l->gold && !c->dirt)
                lay_point_lines(car, l);
        }
    }
    l->driving = true;
    l->headingKnown = false;
    l->acted = 0;
    l->capActed = 0;
    l->capMin = 0.0f;
    l->aimTotal = 0;
    l->minSpeed = 0.0f;
    l->steerOffset = 0.0f;
    l->steerCarried = 0.0f;
    l->logged = false;
    l->goldBraked = false;
    l->goldLastD = -1.0f;
    l->goldPassed = 0;
    l->goldWorst = 0.0f;
    l->goldWorstAt = -1;
    for (int k = 0; k < kGoldMax; k++)
        l->goldBrakeSeen[k] = false;
    l->goldAim = 0;
    l->ptOn = 0;
    l->ptFrames = 0;
    l->grassFrames = 0;
    l->liftFrames = 0;
    l->boxLaunch = 0;
    l->boxShifts = 0;
    for (int k = 0; k < l->ptLines; k++)
        l->ptLine[k].done = false;
    l->goldNext = 0;                            /* the points behind the car not passed this run */
    while (l->goldNext < l->goldCount && l->goldPt[l->goldNext].at < car->st.lapDistance)
        l->goldNext++;
#ifdef GT3PC_LICENSE_TUNING
    {
        const char *s = getenv("GT3PC_LICENSE_FRAMES");

        l->frames = s != NULL && strcmp(s, "0") != 0;
        l->frameNo = 0;
    }
#endif
    if (l->par.off)
        return;
    if (l->par.step != 0 && !l->stepped) {
        AIDriver *ai = &car->ai;

        l->stepFrom = ai->speedStep;
        l->stepped = ai_step_speed(ai, l->par.step) != 0;
        pclog::write("%s: pace step: car %d speedStep %d -> %d (step %d)", prefix(car), (int)car->st.carIndex,
                     l->stepFrom, (int)ai->speedStep, l->par.step);
    }
    if (l->par.corner != 1.0f && !l->cornered) {
        AIParams *p = &car->ai.params;
        const float was = p->cornerScale;

        l->cornered = true;
        p->cornerScale *= l->par.corner;
        pclog::write("%s: corner scale: car %d cornerScale %.3f -> %.3f", prefix(car), (int)car->st.carIndex,
                     (double)was, (double)p->cornerScale);
    }
    if (!l->ctx.dirt && !l->profiled) {
        AIParams *p = &car->ai.params;

        l->profiled = true;
        l->brakeScale = p->brakeScale;
        l->slideThrottle = p->slideThrottle;
        l->steerRate = p->steerRate;
        if (p->brakeScale < l->par.brake)
            p->brakeScale = l->par.brake;
        p->slideThrottle *= kSafeSlide;
        p->steerRate *= kSafeSteerRate;
        pclog::write("%s: safe profile: car %d brakeScale %.3f -> %.3f, slideThrottle %.3f -> %.3f, slideBrake %.3f "
                     "(kept), steerRate %.3f -> %.3f",
                     prefix(car), (int)car->st.carIndex, (double)l->brakeScale, (double)p->brakeScale,
                     (double)l->slideThrottle, (double)p->slideThrottle, (double)p->slideBrake,
                     (double)l->steerRate, (double)p->steerRate);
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
    l->steerCarried = 0.0f;
    if (l->cornered) {
        /* divided back: a change made meanwhile (ai_reduce_pace at the end) stays */
        l->cornered = false;
        car->ai.params.cornerScale /= l->par.corner;
    }
    if (l->stepped) {
        l->stepped = false;
        ai_step_speed(&car->ai, l->stepFrom - car->ai.speedStep);
    }
    if (l->boxKnown)
        car->ai.unk_AE = 0;                     /* the stop's approach (T366) left to the next take */
    if (l->profiled) {
        AIParams *p = &car->ai.params;

        l->profiled = false;
        p->brakeScale = l->brakeScale;
        p->slideThrottle = l->slideThrottle;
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
    /* carry under 1, the computer's frame without pc_autopilot_license_aim:
     * the last offset's share taken off its output instead */
    if (l->steerCarried != 0.0f) {
        ai->steer -= l->steerCarried;
        l->steerCarried = 0.0f;
    }
    if (!l->runLogged) {
        l->runLogged = true;
        pclog::write("%s: run from %.2f m at %.2f %.2f (car %d)", prefix(car), (double)st->lapDistance,
                     (double)st->pos[0], (double)st->pos[1], (int)st->carIndex);
    }
    {
        int nearest = -1;
        float nd = 1e30f;

        for (int i = 0; i < l->pylonCount; i++) {
            const float dx = l->pylon[i].x - st->pos[0], dy = l->pylon[i].y - st->pos[1];
            const float d = sqrtf(dx * dx + dy * dy);

            if (d < l->pylonNear[i]) {
                l->pylonNear[i] = d;
                l->pylonNearAt[i] = st->lapDistance;
            }
            if (d < nd) {
                nd = d;
                nearest = i;
            }
        }
        if (st->fault != 0 && !l->faultLogged) {
            const float v = sqrtf(st->vel[0] * st->vel[0] + st->vel[1] * st->vel[1]);

            l->faultLogged = true;
            pclog::write("%s: fault %d at %.2f m (car %d at %.2f %.2f, %.1f km/h; nearest pylon %d, %.2f m)",
                         prefix(car), (int)st->fault, (double)st->lapDistance, (int)st->carIndex, (double)st->pos[0],
                         (double)st->pos[1], (double)(v * kMsToKmh), nearest, (double)nd);
        }
    }
    if (st->finished != 0) {
        l->steerOffset = 0.0f;
        log_stopped(car, l);
        log_guard(car, l);
        return;
    }
    if (l->par.off) {
#ifdef GT3PC_LICENSE_TUNING
        if (l->frames) {
            GuardFrame g = GuardFrame();

            g.guardOff = true;
            g.speed = sqrtf(st->vel[0] * st->vel[0] + st->vel[1] * st->vel[1]);
            for (int k = 0; k < kAheadCount; k++)
                g.mask[k] = -1;
            g.hit = -1;
            g.thrIn = ai->throttle;
            g.brkIn = ai->brake;
            frame_trace(car, l, &g);
        }
#endif
        return;                                 /* the licence mode off: the computer's inputs as they are */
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
    int mask[kAheadCount] = { -1, -1, -1 };     /* the trace's: each time ahead probed */
    int hit = -1;
    /* the gold path's marks on the car's stretch (none elsewhere) */
    const int mark = gold_mark(l, st->lapDistance);
    const bool walls = (mark & kGoldMarkWall) != 0;
    if (speed > 1.0f) {
        for (int k = 0; k < kAheadCount; k++) {
            const int m = wheels_out(car, l, kAhead[k], speed, heading, turn, surface, walls);

            mask[k] = m;
            if (bits(m) >= kWheelsOut) {
                act = kAheadWeight[k];
                side = bits(m & 5) - bits(m & 10);
                hit = k;
                break;
            }
        }
#ifdef GT3PC_LICENSE_TUNING
        /* the trace shows the times beyond the nearest too (nothing acts on them) */
        for (int k = hit + 1; l->frames && hit >= 0 && k < kAheadCount; k++)
            mask[k] = wheels_out(car, l, kAhead[k], speed, heading, turn, surface, walls);
#endif
    }
    const bool sliding = fabsf(slip) > kSlideAngle;
    const float brkIn = ai->brake;
    const float thrIn = ai->throttle;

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
    /* the gold path's speeds stand for the computer's (and the slalom
     * path's); the deceleration measured while it brakes hard */
    float cap = 0.0f;
    bool capOn = false;
    bool goldOn = false;
    bool pointOn = false;
    if (l->gold) {
        if (l->goldBraked && car->dt > 0.0f && !sliding) {
            float dec = (l->goldLastSpeed - speed) / car->dt;

            if (dec > 0.0f) {
                if (dec < kGoldDecelMin)
                    dec = kGoldDecelMin;
                if (dec > kGoldDecelMax)
                    dec = kGoldDecelMax;
                l->goldDecel += (dec - l->goldDecel) * kGoldDecelMean;
            }
        }
        gold_points(car, l, speed);
        bool curve;
        float g = gold_cap(l, st->lapDistance, &curve);
        /* a point line's speeds where they are lower */
        point_track(car, l);
        bool pcurve;
        const float pc = point_cap(l, st->lapDistance, &pcurve);
        if (pc >= 0.0f && (g < 0.0f || pc < g)) {
            g = pc;
            curve = pcurve;
            pointOn = true;
            l->ptFrames++;
        }
        if (g >= 0.0f && !(l->boxKnown && fabsf(l->stopAt - st->lapDistance) < kBoxNear)) {
            goldOn = true;
            cap = g;
            if (speed < g) {
                ai->throttle = 1.0f;
                ai->brake = 0.0f;
            } else if (speed <= g + kGoldOver) {
                ai->throttle = (g + kGoldOver - speed) / kGoldOver;
                ai->brake = 0.0f;
            } else {
                float b = curve ? kGoldCurveBrake : (speed - g) * kGoldHoldGain;

                if (!curve && b < kGoldHoldMin)
                    b = kGoldHoldMin;
                if (b > 1.0f)
                    b = 1.0f;
                ai->throttle = 0.0f;
                ai->brake = b;
            }
        }
    }
    /* on a dirt line its speeds stand for the computer's (and for the gold
     * path's, unless those are lower) */
    bool lineOn = false;
    if (l->gold && l->ctx.dirt && speed > 1.0f && in_dirt_line(l, st->lapDistance)) {
        const float c = corner_cap(l, st->lapDistance);

        if (!goldOn || (c > 0.0f && c < cap)) {
            lineOn = true;
            cap = c;
            if (hold_cap(ai, speed, cap)) {
                if (l->capActed == 0 || cap < l->capMin)
                    l->capMin = cap;
                l->capActed++;
            }
        }
    }
    /* on a stretch marked lift, no throttle and no brake (the guard's below) */
    const bool lift = (mark & kGoldMarkLift) != 0;
    if (lift) {
        ai->throttle = 0.0f;
        ai->brake = 0.0f;
        l->liftFrames++;
    }
    /* the braking the gold path or the computer asks, before the guard's */
    const float brkPlan = ai->brake;
    /* on the slalom path its speeds stand for the racing line's */
    if (!l->gold && surface && speed > 1.0f && !sliding && in_path(l, st->lapDistance)
        && !(l->boxKnown && fabsf(l->stopAt - st->lapDistance) < kBoxNear)) {
        capOn = true;
        cap = corner_cap(l, st->lapDistance);
        if (hold_cap(ai, speed, cap)) {
            if (l->capActed == 0 || cap < l->capMin)
                l->capMin = cap;
            l->capActed++;
        }
    }
    /* a stretch marked kerb or grass allowed: the throttle cut, no brake */
    const bool kerbOnly = act > 0.0f && (mark & kGoldMarkKerb) != 0;
    if (act > 0.0f) {
        ai->throttle *= 1.0f - act;
        if (!kerbOnly && ai->brake < act * kGuardBrake)
            ai->brake = act * kGuardBrake;
    }
    /* near the box the stop's braking stands */
    const bool stopNear = l->boxKnown && fabsf(l->stopAt - st->lapDistance) < kBoxNear;
    const bool slideCut = sliding && ai->brake > kSlideBrake && !stopNear;
    if (slideCut)
        ai->brake = kSlideBrake;
    /* on dirt, on a stretch so marked, a slide lifts the throttle */
    const bool dirtLift = l->ctx.dirt && (mark & kGoldMarkDirtLift) != 0 && sliding
                          && ai->throttle > kDirtSlideThrottle;
    if (dirtLift)
        ai->throttle = kDirtSlideThrottle;
    /* on a dirt line its steering stands for the computer's */
    const bool lineSteer = l->gold && l->ctx.dirt && l->aimSet && ai->recover == 0 && st->speedX > 1.0f
                           && in_dirt_line(l, st->lapDistance);
    if (lineSteer)
        ai->steer = dirt_steer(car, l, speed, slip);
    l->lineSteered = lineSteer;
    l->lineSteer = ai->steer;
    /* on a stretch marked grass on purpose, wheels off keep the throttle;
     * with the gold path, slow and the nose to the course, kGrassThrottle */
    const bool offWould = off >= kWheelsOut && ai->throttle > kOffThrottle;
    const bool grassKept = offWould && (mark & kGoldMarkGrass) != 0;
    bool grassThr = false;
    if (offWould && !grassKept && l->gold && speed < kGrassSpeed && l->aimSet) {
        const float fx = st->rot[0][0], fy = st->rot[0][1];
        const float dot = fx * l->aimX + fy * l->aimY, cross = fx * l->aimY - fy * l->aimX;

        grassThr = fabsf(atan2f(cross, dot)) < kGrassAim;
    }
    l->aimSet = false;
    const bool offCut = offWould && !grassKept;
    if (offCut) {
        ai->throttle = grassThr ? (ai->throttle < kGrassThrottle ? ai->throttle : kGrassThrottle) : kOffThrottle;
        if (grassThr)
            l->grassFrames++;
    }
    if (l->gold) {
        l->goldBraked = ai->brake >= kGoldMeasureBrake && ai->throttle <= 0.0f;
        l->goldLastSpeed = speed;
        gold_brake_seen(car, l, speed, brkPlan);
    }
    /* on a stretch marked manual box, the launch and the upshifts a manual
     * box gives */
    bool launch = false, upshift = false;
    if ((mark & kGoldMarkManualBox) != 0)
        manual_box(car, l, &launch, &upshift);
#ifdef GT3PC_LICENSE_TUNING
    trace_frame(car, l, speed, act, side, off, slip);
    if (l->frames) {
        GuardFrame g = GuardFrame();

        g.speed = speed;
        g.slip = slip;
        for (int k = 0; k < kAheadCount; k++)
            g.mask[k] = mask[k];
        g.hit = hit;
        g.act = act;
        g.side = side;
        g.off = off;
        g.thrIn = thrIn;
        g.brkIn = brkIn;
        g.cap = cap;
        g.capOn = capOn;
        g.goldOn = goldOn;
        g.slideCut = slideCut;
        g.offCut = offCut;
        g.grassKept = grassKept;
        g.mark = mark;
        g.kerbOnly = kerbOnly;
        g.dirtLift = dirtLift;
        g.lineOn = lineOn;
        g.lineSteer = lineSteer;
        g.pointOn = pointOn;
        g.grassThr = offCut && grassThr;
        g.launch = launch;
        g.upshift = upshift;
        frame_trace(car, l, &g);
    }
#else
    (void)mask;
    (void)hit;
    (void)thrIn;
    (void)capOn;
    (void)goldOn;
    (void)lineOn;
    (void)pointOn;
    (void)launch;
    (void)upshift;
#endif
    if (act <= 0.0f && off < kWheelsOut && !(sliding && brkIn > kSlideBrake && !stopNear) && !dirtLift
        && l->steerOffset == 0.0f)
        return;
    if (l->acted == 0 || speed < l->minSpeed)
        l->minSpeed = speed;
    l->acted++;
}

namespace {

void aim_point(RaceCarState *car, LicCar *l, float look, float *dx, float *dy)
{
    DynCarState *st = &car->st;

    /* carry under 1: the computer steers on from its own steering plus
     * only carry of the last frame's offset, not from the car's with all of
     * it (ai_reset_outputs read it; ai_stop reads the car's again) */
    if (l->steerCarried != 0.0f) {
        car->ai.steer -= l->steerCarried;
        st->steer -= l->steerCarried;
        l->steerCarried = 0.0f;
    }
    if (!l->driving || l->par.off || st->finished != 0 || car->ai.line != kRacingLine || car->ai.recover != 0)
        return;
    /* the gold path: its offset added to the computer's own point, across
     * the racing line there; where it gives none (0), the slalom path below
     * steers as without the gold path (the slaloms' tables hold speeds only) */
    /* a point line: its own point ahead, by the car's position on it */
    if (l->gold && l->ptLines > 0) {
        point_track(car, l);
        if (l->ptOn != 0) {
            const float speed = sqrtf(st->vel[0] * st->vel[0] + st->vel[1] * st->vel[1]);
            float reach = kPointAim * kPathLook * speed;

            if (reach < kPathLookMin)
                reach = kPathLookMin;
            point_aim(car, l, reach, dx, dy);
            l->goldAim++;
            return;
        }
    }
    if (l->gold) {
        const float d = st->lapDistance + look;
        const float o = gold_offset(l, d);
        float x, y, h, nx, ny;

        if (gold_segment(l, d) >= 0 && o != 0.0f) {
            if (line_frame(car->dc->GetEnemyLineProcessorOld(), l->goldNode, d, &x, &y, &h, &nx, &ny) < 0)
                return;
            *dx += nx * o;
            *dy += ny * o;
            l->goldAim++;
            return;
        }
    }
    if (l->segCount == 0)
        return;
    /* while the computer's own look-ahead point is on the path */
    if (path_offset(l, st->lapDistance + look) == 0.0f)
        return;
    const float speed = sqrtf(st->vel[0] * st->vel[0] + st->vel[1] * st->vel[1]);
    const float scale = in_dirt_line(l, st->lapDistance + look) ? kDirtLineAim : l->par.aim;
    float reach = scale * kPathLook * speed;
    if (reach < kPathLookMin)
        reach = kPathLookMin;
    const float a = st->lapDistance + reach;
    CourseLines *cl = car->dc->GetEnemyLineProcessorOld();
    const int hint = car->ai.corner > 0 ? car->ai.corner - 1 : 0;
    float x, y, h, nx, ny;
    if (line_frame(cl, hint, a, &x, &y, &h, &nx, &ny) < 0)
        return;
    const float o = path_offset(l, a);
    *dx = x + nx * o - st->pos[0];
    *dy = y + ny * o - st->pos[1];
    l->aimTotal++;
}

}  // namespace

void pc_autopilot_license_aim(RaceCarState *car, float look, float *dx, float *dy)
{
    LicCar *l = lic(car);

    if (l == NULL)
        return;
    aim_point(car, l, look, dx, dy);
    /* the point the computer steers to this frame (the dirt line's steering) */
    l->aimSet = true;
    l->aimX = *dx;
    l->aimY = *dy;
}

int pc_autopilot_license_stop(const RaceCarState *car, float *x, float *y, float *at, float *slack)
{
    const LicCar *l = lic(car);

    if (l == NULL || !l->driving || l->par.off || !l->boxKnown)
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

    if (l == NULL || !l->driving || l->par.off)
        return;
    if (l->par.carry < 1.0f)
        l->steerCarried = (1.0f - l->par.carry) * l->steerOffset;
    if (l->steerOffset == 0.0f)
        return;
    st->steer += l->steerOffset;
}

/* the direct start's first page of the test: START taken once */
static bool g_directGo = false;

const char *pc_autopilot_license_direct(void)
{
#ifdef GT3PC_LICENSE_TUNING
    static char code[8];
    const char *s = getenv("GT3PC_LICENSE_START");

    if (s == NULL || *s == '\0')
        return NULL;
    /* L0B, L0A, LIB, LIA, L0S or L0R, 000, the test 1..8: the 48 tests */
    static const char *const kLicences[] = { "L0B", "L0A", "LIB", "LIA", "L0S", "L0R" };
    bool ok = strlen(s) == 7 && strncmp(s + 3, "000", 3) == 0 && s[6] >= '1' && s[6] <= '8';
    if (ok) {
        ok = false;
        for (unsigned i = 0; i < sizeof kLicences / sizeof kLicences[0]; i++)
            if (strncmp(s, kLicences[i], 3) == 0)
                ok = true;
    }
    if (!ok) {
        pclog::write("PC: autopilot: license start %.32s refused (not a licence test's code: L0B, L0A, LIB, LIA, "
                     "L0S or L0R, 000, the test 1..8); the game opens as usual", s);
        return NULL;
    }
    memcpy(code, s, 8);
    return code;
#else
    return NULL;
#endif
}

void pc_autopilot_license_direct_start(const char *code)
{
    gt2k_game::MenuStatus *menu = getGameStatus()->getMenuStatus();

    /* as action_go_license (T037) */
    menu->setEvent(code);
    getGameStatus()->day++;
    pc_challenge_day_passed();
    pclog::write("PC: autopilot: license start %s path direct", code);
    g_directGo = true;
#ifdef GT3PC_LICENSE_TUNING
    /* GT3PC_LICENSE_START_MENU=1: the test's first page is the menu's too
     * (START, DEMO, ...), so a caller can pick the test's DEMO without the
     * walk through the menus */
    const char *m = getenv("GT3PC_LICENSE_START_MENU");
    if (m != NULL && strcmp(m, "1") == 0) {
        g_directGo = false;
        pclog::write("PC: autopilot: license start %s first page the menu's", code);
    }
#endif
}

int pc_autopilot_license_direct_go(void)
{
    if (!g_directGo)
        return 0;
    g_directGo = false;
    return 1;
}

#endif /* !_WIN32 */
