/* pc_autopilot_license.h - PC (no original; Linux only: the whole module is
 * left out of the Windows build): the autopilot in a licence test.
 *
 * When the autopilot takes a car in a licence test (the race rules'
 * licenseType is not 0) it reads the test once (its context: the type, the
 * race and its kind and index, the gold, silver and bronze times, a dirt
 * course, the course's objects - the pylons -, the laps and the lap length)
 * and logs "PC: autopilot: license mode <race> type <t> gold <ms> dirt
 * <0|1> pylons <n> ...".  The context is kept until the car's next start
 * (pc_autopilot_license_reset) for the code that drives the tests' parts.
 *
 * On a course that is not dirt the take also makes the computer driver
 * careful (its AIParams: brakeScale at least 1.1, a braking margin;
 * slideThrottle and slideBrake x 1.3, a stronger lift and brake beyond the
 * steering limit; steerRate x 0.95); the give-back puts the original values
 * back.  ("PC: autopilot: safe profile ..." logs them.)
 *
 * The guard, each frame the autopilot drives the car of a test, after the
 * computer driver's decision and before it reaches the car: the four wheels
 * are carried 0.4, 0.8 and 1.2 s ahead along the car's present arc (its
 * speed and its heading's turn rate) and the road under each is probed
 * (RaceCourse::getContact), with a point 0.6 m beyond each wheel on its
 * side for the road's edge (the body against a wall).  At the nearest time
 * two or more of them come out on an off-course surface
 * (ground_is_off_course) or off the road, the throttle is cut by 1, 0.5 or
 * 0.25 (the nearer the harder), the brake applied at 0.6 times that, and the steering
 * eased away from the side they come out on (pc_autopilot_license_steer,
 * after the computer's output); while the car slides (a body slip angle
 * above 0.25 rad) the brake is held at 0.3; while two or more wheels are
 * already off the course the throttle is held at 0.2 at most.  On a dirt
 * course (no course-out rule) only the road's edge counts.  Every input is
 * the replayed race's (the car's state, the course), so a replay repeats
 * it.  The car stays DRIVER_PAD and its fault byte is never touched: the
 * tests' rules judge it as the player's.  When the autopilot's run ends
 * (the test's end, the give-back) "PC: autopilot: guard <frames> <km/h>"
 * logs the frames it acted on and the lowest speed it saw while acting (0
 * frames: -1). */
#ifndef GAME_APP_PC_AUTOPILOT_LICENSE_H
#define GAME_APP_PC_AUTOPILOT_LICENSE_H

#ifndef _WIN32

class RaceCarState;

/* The test, read at the take. */
struct PcLicenseContext {
    bool        known;                      /* read (a licence test, the autopilot took the car) */
    int         type;                       /* RaceRuleOptions.licenseType: 1 stop in the box, 2 to the line,
                                               3 multi-lap */
    const char *race;                       /* the race's name (db_race_name: "L0A0006") */
    int         kind;                       /* race_name_split: RACE_KIND_LICENSE_B .. _R */
    int         index;                      /* race_name_split's index */
    int         gold;                       /* ms (RaceOrganization::getTargetTime 1..3) */
    int         silver;
    int         bronze;
    bool        dirt;                       /* DynamicsConductor::isDirtCourse */
    int         pylons;                     /* the runway's objects (Runway.objectCount) */
    int         laps;                       /* RaceRuleOptions.laps */
    float       length;                     /* the lap's length, m */
};

/* The context of car `carIndex', NULL when it has none. */
const PcLicenseContext *pc_autopilot_license(int carIndex);
/* The autopilot took the car (pc_autopilot_update): the context and the
 * safe profile. */
void pc_autopilot_license_take(RaceCarState *car);
/* The autopilot gave the car back: the original profile, the guard's log. */
void pc_autopilot_license_give_back(RaceCarState *car);
/* DynCar_initialize (pc_autopilot_reset): the car's licence state cleared. */
void pc_autopilot_license_reset(RaceCarState *car);
/* car_input_update (T342), between car_input_ai and car_input_ai_apply of a
 * pad-driven car the computer drives: the guard. */
void pc_autopilot_license_guard(RaceCarState *car);
/* car_input_update (T342), after car_input_ai_apply of that car: the
 * guard's steering offset added to the steering. */
void pc_autopilot_license_steer(RaceCarState *car);

#endif /* !_WIN32 */

#endif /* GAME_APP_PC_AUTOPILOT_LICENSE_H */
