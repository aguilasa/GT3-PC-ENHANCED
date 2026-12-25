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
 * slideThrottle x 1.3, a stronger lift beyond the steering limit, with
 * slideBrake left as it is; steerRate x 0.95); the give-back puts the
 * original values back.  ("PC: autopilot: safe profile ..." logs them.)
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
 * above 0.25 rad) the brake is capped at 0.3; while two or more wheels are
 * already off the course the throttle is held at 0.2 at most (with the gold
 * path below, under 60 km/h and with the car's nose within 0.5 rad of the
 * computer's aim, at 0.6: it drives back from the grass).  On a dirt
 * course (no course-out rule) only the road's edge counts.  Every input is
 * the replayed race's (the car's state, the course), so a replay repeats
 * it.  The car stays DRIVER_PAD and its fault byte is never touched: the
 * tests' rules judge it as the player's.  When the autopilot's run ends
 * (the test's end, the give-back) "PC: autopilot: guard <frames> <km/h>"
 * logs the frames it acted on and the lowest speed it saw while acting (0
 * frames: -1).
 *
 * The stop in the box (a licenseType 1 test): the box is not in the data
 * but in the road - the triangles whose attr2 has bit 2 (car_stopped_in_box,
 * T359).  At the take the racing line (6) is walked over the lap every
 * 0.25 m (line_point_at) and the road under each point probed
 * (RaceCourse::getContact); the first run of points on the box is the box
 * along the line, its middle the stop point (its course distance from
 * RaceCourse::getLapDistance).  "PC: autopilot: stop box at <m> ..." logs
 * it (the run's ends, its length, and the box's width across the line at
 * the stop point).  The computer driver starts braking for that point as
 * it does for the Pod race's stop (T366 ai_brake_factor: the braking point
 * from the tyres' grip, pc_autopilot_license_stop giving a point on the
 * racing line in the box's far part - its middle plus the slack below -
 * while the autopilot drives the car of such a test and it has not
 * finished: the game's estimate of the braking is cautious).
 * The approach then differs from the Pod's (10 km/h for the last 20 m,
 * still within 0.5 m; a car slowed to 10 km/h farther off drives on at full
 * throttle): it holds pc_autopilot_license_stop_speed, the speed a
 * 10 m/s^2 braking would end at the box's middle from (at least 10 km/h),
 * and brakes to a stop anywhere from half the box's run less 3 m (the
 * slack) short of its middle.  The guard keeps
 * its course-out and edge checks; within 30 m of the point it no longer
 * eases the brake for a slide.  The approach's state (AIDriver unk_AE) is
 * cleared at the give-back and the reset.  At the frame the test ends
 * "PC: autopilot: stopped at <m> ..." logs where the car is, its
 * wheels on the box, its speed and car_stopped_in_box.
 *
 * The pylons (a test with course objects): at the take each one's nearest
 * point of the racing line (6, walked every 0.25 m), its offset from the
 * line there and the road across the line there (RaceCourse::getContact
 * every 0.25 m, the course-out rule's surfaces) are found; a pylon on the
 * road or within 4 m of its edge belongs to a slalom; one with no other
 * such pylon within 20 m along the line on its side is a lone one (a row
 * of cones is a gate the racing line already rounds at the computer's own
 * speeds).  Over each stretch of 6 or more lone pylons (250 m or less
 * apart; outside a stop test) a slalom path is laid every 4 m: the
 * road less 0.3 m each side, the path's centre kept 2.5 m from each
 * pylon's centre on the racing line's side, and within that corridor the
 * least curved way (each point moved to its neighbours' curvature, coarse
 * to fine), joining the line at both ends.  While the computer driver's
 * look-ahead point is on it, the path's own point 0.4 s of the car's speed
 * ahead (at least 12 m) stands for it (pc_autopilot_license_aim); on the
 * path the guard sets the speed from the path's curvature (16 m/s^2, a
 * 7 m/s^2 braking to it) in place of the racing line's corner speeds, and
 * counts a wheel inside a pylon's sphere as off the course.
 * "PC: autopilot: pylon <i> at ..." and "slalom path ..." log them at the
 * take; at the run's end "pylon <i> passed: ..." the car's centre nearest
 * each pylon it came within 20 m of.
 *
 * The parameters (PcLicenseParams): the slalom path's lateral acceleration
 * (kCapLat), its clearance round each pylon (kPathClear), the aim's reach
 * on it in units of 0.4 s (kPathLookScale), the safe profile's braking
 * margin (kSafeBrakeScale), the computer's corner speeds (its AIParams
 * cornerScale times kCornerScale from the take, divided back at the
 * give-back) and the share of the guard's steering offset carried into
 * the next frame (kGuardCarry 1: the computer steers on from the car's
 * steering, offset included, so the offset adds up while the guard acts;
 * under 1: 1 - carry times the frame's offset is taken off again before
 * the computer steers, in pc_autopilot_license_aim, or in the guard when
 * the computer did not get there - 0, none of it carried), `off', the
 * licence mode turned off for the test (a test the computer passes on its
 * own and the licence mode slows: no safe profile, no corner scale, no
 * slalom path, no box stop and a guard that only logs - the computer
 * drives it as it drives a race; "PC: autopilot: license mode off <race>"
 * logs it at the take), and `step', the test's pace step: the computer's
 * corner speeds moved by that many speedSteps of 10 km/h (ai_step_speed,
 * T367: within -2..2) from the take, moved back at the give-back (0: none;
 * "PC: autopilot: pace step ..." logs it).  The FAST pace of
 * [Game] AutopilotPace (the F2 menu) is never applied in a licence test:
 * the test's own pace is these parameters and the gold path below ("PC:
 * autopilot: pace fast ignored ..." at a take with the FAST bit on).  At
 * the take they come from a constant table by the test's race
 * code ("LIB0006"; a test without an entry keeps the defaults above, which
 * leave the computer and the guard as they were), so a replay drives with
 * the same ones.  A test build - compiled with GT3PC_LICENSE_TUNING
 * defined (-DCMAKE_CXX_FLAGS="-m32 -DGT3PC_LICENSE_TUNING"), never the
 * delivery one - also reads GT3PC_LICENSE_PARAMS ("lat=16 clear=2.5 aim=1
 * brake=1.1 corner=1 carry=1 off=0 step=0": any of the eight, the rest
 * kept), which stands over the table for the parameter search, and GT3PC_LICENSE_TRACE
 * ("<from> <to>", course distances in m: the guard's frames there, and
 * one a second while the car is under 2 m/s, as "PC: autopilot: trace
 * ...").  "PC: autopilot: license params <race> ... source <default|table|
 * test>" logs the ones used (once more with the source "gold" when the
 * gold path below changes the brake).  The test build also reads GT3PC_LICENSE_FRAMES
 * (set, and not "0"): every frame the guard runs while the autopilot drives
 * the test, "PC: autopilot: frame <n> <m> m <km/h> km/h lat <m> ahead <FL FR
 * RL RR at 0.4 s> <0.8 s> <1.2 s> at <the nearest time with two or more
 * out> attr <each wheel's road attr, -1 off the road> off <wheels off the
 * course> guard <what it did> ..." - the course distance, the speed, the
 * offset from the racing line (left: +), the wheels the guard sees out
 * ahead, the surfaces under the wheels and the guard's action with the
 * inputs before and after it ("gold": the gold path's speeds below, its cap
 * in `cap'; "kerb": no brake for the wheels ahead on a kerb stretch;
 * "dirtlift": the throttle capped for a slide on dirt; "grass": wheels off
 * on a grass-on-purpose stretch, the throttle not capped; "line" and
 * "linesteer": a dirt line's speeds and its steering; "point": a point
 * line's speeds; "grassthr": wheels off, the throttle held at 0.6, not 0.2;
 * "launch" and "upshift": the manual box's clutch in and its upshift),
 * then "mark <n>", the gold path's marks on the car's stretch (0 none),
 * "line <m>", the dirt line's offset from the racing line at the car ("-"
 * off any dirt line), "point <m>", the car's distance from the point
 * line it follows (left: +; "-" on none), and "gear <n> clutch <state> rpm
 * <rpm>", the car's gear, its clutch's state (0 free, 1 locked, 2
 * slipping, 3 in a shift) and its rpm as the guard saw them, before the
 * frame's physics.  Neither trace changes what the guard does.
 *
 * The gold path ([Autopilot] LicenseGoldPath=on in gt3pc.ini, off by
 * default; read at the take): a test with a gold-path table - a constant
 * table by the race code: points in course order, each {course distance,
 * target speed (km/h), offset from the racing line (m, left: +), gear (the
 * human's, 0 none: logged only - the car's gearbox shifts by itself, but
 * for the mark 64 below, and the computer's AIDriver.gear is only the
 * display's suggestion, T363),
 * mark (for the guard on the stretch from it to the next point, the sum of:
 * 1 kerb or grass allowed - wheels seen out ahead only cut the throttle,
 * no brake added; 2 grass on purpose - wheels off the course do not cap
 * the throttle; 4 the wheels ahead also
 * out where they or the body's side cross a solid wall; 8 on dirt, the
 * throttle at most 0.3 while the car slides; 16 on dirt, a dirt line,
 * below; 32 on a course that is not dirt, a point line, below; 64 the
 * manual box, below; 128 the human's braking point, below; 0 none: the
 * guard as elsewhere)}, and a scale on the speeds - is driven by it from the take on
 * (a test whose licence mode is off drives in it then and logs ", the
 * licence mode on for it"; for it, and for a table with a point marked 128,
 * the safe profile's brakeScale is at least 1.0 in place of the parameters'
 * brake, and a second "license params" line with the source "gold" logs
 * that).  A dirt line, laid at the take
 * from each point marked 16 to the next on a dirt course ("PC: autopilot:
 * dirt line <from> .. <to> m ..."), is the slalom path's least curved way
 * through the road with the car's centre kept on the course's surface, no
 * pylons: its point 0.48 s of the speed ahead stands for the computer's
 * aim, its curvature's speeds at 24 m/s^2 lateral (the slalom path's
 * braking to them) for the computer's throttle and brake - and for the
 * gold path's unless those are lower -, and the computer's steering rule
 * (T366) turned both ways for its steering: the yaw rate toward the arc
 * through the aim less twice the body slip angle, the gain twice the
 * computer's, the correction held to the front tyres' peak slip angle.  A
 * point line, laid at the take from each point marked 32 to the next on a
 * course that is not dirt ("PC: autopilot: point line <from> .. <to> m
 * ..."), is a path of points 3 m apart along its own length (the racing
 * line walked, not the course distance, which runs unevenly through a
 * hairpin): the least curved way through the road with the car's centre
 * 1.5 m inside its edges and, by a pylon, the slalom path's clearance, its
 * ends on the racing line.  The car follows it by its position: the point
 * nearest to it and its length along the line there, from the first
 * point's course distance to the line's last point.  Its point 0.4 s of the
 * speed ahead (at least 12 m) stands for the computer's aim, and its
 * curvature's speeds at 13 m/s^2 lateral, with the gold path's braking to
 * each point ahead (from 250 m before the line too), for the gold path's
 * where lower.  "PC: autopilot: point line speeds <n> frames, grass
 * throttle <n> frames" at the run's end counts the frames its speeds stood
 * and those the throttle was held at 0.6 with wheels off.  The manual box,
 * on a stretch marked 64 (not on an electric, CVT or clutchless box): the
 * computer drives the automatic, whose clutch from a standstill waits for
 * 3/4 of the rev limit and whose upshift frees the engine until it comes
 * down to the wheels with the throttle shut; there, standing with the
 * clutch free and the throttle open, the clutch goes in at once, and with
 * the clutch locked, the throttle over 0.25 and no brake, 50 rpm under the
 * rev limit the guard shifts up itself as GT3's manual modes 3 and 6 do -
 * the clutch kept locked, the axles spun to the engine's speed in the new
 * gear -, the gear then held 12 frames.  "PC: autopilot: manual box launch
 * <n> frames, upshifts <n>" at the run's end counts them.  A point whose target speed is
 * 0 holds none: no target on the stretches from and to it and no braking
 * toward it, so a table may only mark stretches.  The target at course
 * distance d: between two points that hold a speed, the higher of their
 * speeds (rising, the car speeds up to the next one's; falling, it holds
 * the first one's until the braking below); past the last point none.  The
 * cap is the lowest of that and, for each point ahead within
 * 250 m, the speed from which a braking of 0.85 times the measured
 * deceleration ends at that point's speed (the deceleration starts at 10
 * m/s^2 and follows the car's while the brake is at 0.9 or more and the
 * throttle 0: a running mean, within 4 .. 14 m/s^2), but for a point
 * marked 128 or one after it (up to the next point so marked) while the
 * car is short of that marked point: there it does not brake the car, and
 * where nothing else gives a cap the throttle is held full, so the car
 * brakes from the human's braking point on.  Under the cap, full
 * throttle; up to 0.5 m/s over it the throttle eased to 0; beyond, no
 * throttle and the brake (full while a point's braking sets the cap, else
 * 0.15 per m/s over it, at least 0.15).  That stands
 * for the computer's throttle and brake (and the slalom path's speeds)
 * before the guard, which still acts on it as on the computer's; within
 * 30 m of a stop test's box the stop's braking stands.  From the first
 * point to the last the offset at the computer's look-ahead point is added
 * to that point across the racing line (pc_autopilot_license_aim, in place
 * of the slalom path; where the offset is 0 the slalom path, if any, steers
 * as without the gold path).  "PC:
 * autopilot: gold path <race> on|off ..." logs at the take whether it
 * drives and its table; "gold point <i> at ..." the car's speed and offset
 * as it passes each point, against the point's; "gold path: ..." at the
 * run's end the points passed and the largest speed difference (a point
 * that holds no speed logged, not counted).  The test
 * build also reads GT3PC_LICENSE_GOLD: "off" or "on" over the key, or a
 * table, "<scale> <m> <km/h> <offset> <gear> <mark> ..." (up to 64
 * points), which turns it on and stands over the constant table for the
 * test that runs.  The table, the key and the replayed inputs being the
 * same, a replay drives the same.
 *
 * The direct start (the test build only): a licence test's code in the
 * environment (the variable is named where the test build reads it,
 * pc_autopilot_license_direct: "L0B0003" for B-3, "LIB0003" for IB-3; L0B,
 * L0A, LIB, LIA, L0S or L0R, then 000 and the test 1..8) takes the game from its boot
 * straight to that test (T000's main): no opening movie, no menus.  After
 * the autoload, in place of the menus' first pass, the test is chosen as
 * the License Center's "go_license" chooses it (MenuStatus::setEvent, a day
 * passes) and main runs it as the menus' MAIN_MODE_LICENSE_TEST: the race
 * (car, course, rules) comes from the event alone (run_license_test), whose
 * first page takes START by itself (pc_autopilot_license_direct_go: the
 * race starts; the later pages - retry, replay, exit - are the menu's), and
 * the menus follow when the test is left.  With GT3PC_LICENSE_START_MENU=1
 * the first page is the menu's as well (no START taken: the page waits for
 * a key, its DEMO included; "PC: autopilot: license start <code> first page
 * the menu's" logs it).  "PC: autopilot: license start
 * <code> path direct" logs it; any other value "PC: autopilot: license start <value>
 * refused ..." and the game opens as it does without it.  The delivery
 * build does not read the variable. */
#ifndef GAME_APP_PC_AUTOPILOT_LICENSE_H
#define GAME_APP_PC_AUTOPILOT_LICENSE_H

#ifndef _WIN32

class CarInput;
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
    int         laps;                       /* the race record's numberOfLaps, by pc_race_laps (RaceRuleOptions.laps
                                               without the record) */
    float       length;                     /* the lap's length, m */
};

/* A test's parameters (see above). */
struct PcLicenseParams {
    float lat;                                  /* the slalom path's lateral acceleration, m/s^2 */
    float clear;                                /* the path's distance from each pylon's centre, m */
    float aim;                                  /* the aim's reach on the path, times 0.4 s of speed */
    float brake;                                /* the safe profile's brakeScale, at least */
    float corner;                               /* the computer's cornerScale, times this */
    float carry;                                /* the share of the guard's steering offset carried to the
                                                   next frame: 1 all of it, 0 none */
    bool  off;                                  /* the licence mode off: the computer drives as in a race */
    int   step;                                 /* the pace step: speedSteps of 10 km/h on the corner speeds */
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
 * guard's steering offset added to the steering (with carry under 1, 1 -
 * carry of it taken off again in the next frame before the computer
 * steers). */
void pc_autopilot_license_steer(RaceCarState *car);
/* T366 (ai_brake_factor, ai_drive): 1 while the autopilot drives car `car'
 * in a stop-in-the-box test whose box was found (finished or not: the
 * approach's state lasts until the give-back); *x, *y the point the
 * braking starts for (world: the slack beyond the middle), *at the box's
 * middle (course distance), *slack how far short of it (m) the car may
 * already stop: half the box's run less 3 m. */
int pc_autopilot_license_stop(const RaceCarState *car, float *x, float *y, float *at, float *slack);
/* T366 (ai_drive), braking for the box's middle `d' m ahead (course
 * distance): the speed to hold, m/s - 0 on the box (d under the slack +
 * 0.5 m), else the speed from which a 10 m/s^2 braking ends 0.5 m short
 * of the middle, at least 10 km/h. */
float pc_autopilot_license_stop_speed(const RaceCarState *car, float d);
/* T366 (ai_drive), the look-ahead point `look' m ahead found (*dx, *dy:
 * relative to the car, world axes): while it is on the slalom path and the
 * autopilot drives the car on the racing line, replaced by the path's
 * point the parameter's reach ahead.  Before that, with carry under 1, 1 -
 * carry of the last frame's steering offset is taken off the computer's
 * starting steering. */
void pc_autopilot_license_aim(RaceCarState *car, float look, float *dx, float *dy);
/* T000's main, before the opening movie: the direct start's test code
 * (the environment's code checked), NULL when there is none or it is refused
 * (logged) - always NULL in the delivery build. */
const char *pc_autopilot_license_direct(void);
/* T000's main, in place of the menus' first pass: test `code' chosen as the
 * License Center's go_license chooses it (the event, a day passes). */
void pc_autopilot_license_direct_start(const char *code);
/* T053's run_license_test, for each page of the test: 1 once, for the
 * first page after pc_autopilot_license_direct_start (START taken: the
 * race), else 0 (the page as the menus show it). */
int pc_autopilot_license_direct_go(void);

/* pc_autopilot_update, each frame `frame' of a car the autopilot does not
 * drive (live or in a replay), with the frame's input `in': in the test
 * build (GT3PC_LICENSE_TUNING) with GT3PC_LICENSE_HUMAN set, the car's
 * course distance, speed, offset from the racing line and inputs as a
 * "human frame" log line - a human's run read back from its replay.
 * Nothing in the delivery build. */
void pc_autopilot_license_human(RaceCarState *car, const CarInput *in, int frame);

#endif /* !_WIN32 */

#endif /* GAME_APP_PC_AUTOPILOT_LICENSE_H */
