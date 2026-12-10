/* pc_tuning_advisor.h - PC (no original; Linux only: the whole module is
 * left out of the Windows build): the tuning advisor's game-thread side.
 *
 * It runs from GtmodeControl::waitFrame (T043), so only on the GT mode
 * menu frames: never in a race, the menu demo, the arcade menus or the
 * memory card screens.  Each frame it publishes a heartbeat (a panel drawn
 * on the render thread tells by it whether the GT mode menus are up) and
 * reads what the analysis is based on:
 * - the car in use (GameStatus::getRunningCar: its names and carCode);
 * - the event of MenuStatus::event (a table 0x20 record; it can be stale:
 *   an event left earlier stays there, and a championship's code is its
 *   first race's with the last character + 1), and that event's course:
 *   its label (db_course_name: "trialmt", "r_trialmt" for the reverse
 *   version), its kind (2 = dirt) and its display name.
 * The profile follows: GENERAL without an event (or with one the database
 * does not know).  When the race will not run on the event's course, that
 * course is not known in the menus and the profile is the surface's: with
 * the course forcer on and a forced course set, DIRT or GENERAL by the
 * forced course's kind when the database has it, else by the event's own
 * course kind (a file it does not have is read in place of that course);
 * with the course randomizer drawing the event's course (pc_course_hidden),
 * DIRT for a dirt event in "on" mode, else GENERAL ("extended" draws any
 * surface).  Otherwise DIRT on a dirt course, else the course's base label
 * (the label without "r_").  It is resolved again only when the car, its
 * carCode, the event or the course settings (forcer, forced course,
 * randomizer mode) change.  The SETTINGS tab's PROFILE line (Left and
 * Right) starts at AUTO, this profile; a course, GENERAL or DIRT chosen
 * there takes its place for the settings proposals.
 *
 * Then, with the panel open (platform/tuning_osd.h) or the log on, the
 * purchase analysis.  Every figure comes from a copy of the car in use
 * (GarageCar::assign): each part the car can take (tyres aside) is fitted
 * to its own copy and its power, weight, newly adjustable settings and, with an event, new
 * regulation failures measured there, so nothing is ever fitted to the real
 * car (its equipment and owned-parts hashes are logged before and after).
 * A part's gain is its PS plus the PS-equivalent of its weight change, its
 * score that gain per 1000 credits.  The parts are ranked for the four
 * states of the optional filters (EVENT: what the event needs first, parts
 * it does not allow skipped; VALUE FOR MONEY: the tier and rank of
 * pc_tuning_rules.h before the score); BALANCE is always on, and a greedy
 * plan takes, in that order, what fits in the credits left, one part per
 * category (an NA tune and a turbo kit exclude each other).  The panel
 * shows the state the player chose ([Game] TuningAdvisorFilters), with the
 * parts bought but not fitted, the oil change and the SETTINGS tab.
 *
 * With an event, its rivals: each entry car set up as
 * RaceDataBase::setupEntryCar does, new, its kg/PS from a ShowRoomCar; the
 * best and the median kg/PS and the PS the player's car lacks to reach
 * them (an estimate: the AI's boost and restrictor are not counted).
 *
 * The analysis runs again only when the car, its carCode, its parts (the
 * hash of its fitted equipment or of its owned parts), its oil, the money,
 * the event, the chosen filters or the PROFILE line's choice change.
 *
 * [Debug] TuningAdvisorLog=on (platform/settings.h) writes the context to
 * the log as it changes, and on each change of menu page ("PC: tuning: car
 * <name> (<carCode>) event <code> course <label> kind <n> reverse <0|1>
 * profile <profile> page <page>"; with the course not known, "... reverse
 * <0|1> course-hidden <why> profile <profile> (the surface's) page <page>",
 * <why> being "forcer", "randomizer" or "randomizer-extended"; or "event
 * none profile GENERAL"), "PC: tuning: profile pick ..." on each step of
 * the PROFILE line, and each analysis: "PC: tuning: analysis ..." (the
 * car, money, power, weight,
 * regulation), "real car before/after ..." (the hashes, "same" or
 * "CHANGED"), "rival #<n> ...", "rivals: best ... median ... deficit ..."
 * (or "rivals: none"), one "cand ..." per part to buy, "owned-not-fitted
 * ...", "required ...", "oil-change ...", and per filter state "buy[<state>]
 * #<n> ... pick|skip:<why>", "order filters=<state> ..." and "plan
 * filters=<state> parts=<n> cost=<cr> left=<cr> ...". */
#ifndef GAME_APP_PC_TUNING_ADVISOR_H
#define GAME_APP_PC_TUNING_ADVISOR_H

#ifndef _WIN32

namespace gt2k_menu {
class GtmodeControl;
}

/* GtmodeControl::waitFrame, after the frame: the heartbeat, then the car,
 * the event and the course resolved again if they changed, then the panel's
 * apply or undo asked since the last frame, done on the car in use (a garage
 * car only; the undo snapshot dropped first when a saved game was loaded or
 * the car in use changed), then (panel open or log on) the purchase analysis
 * run again if its inputs changed. */
void pc_tuning_advisor_frame(gt2k_menu::GtmodeControl *ctl);

/* The panel's keys (platform/tuning_osd.cpp, the window's thread): 1 apply
 * the SETTINGS tab's proposals, 2 undo the last apply; done by the next GT
 * mode menu frame (pc_tuning_advisor_frame), turned down when none runs in
 * time.  3 and 4 step the SETTINGS tab's PROFILE line to the next and the
 * previous choice (AUTO, each course, GENERAL, DIRT; round).  Any thread. */
void pc_tuning_advisor_request(int what);

/* The heartbeat: the monotonic milliseconds of the last GT mode menu frame
 * (0: none yet).  Any thread. */
unsigned long long pc_tuning_advisor_heartbeat_ms();

/* A GT mode menu frame ran in the last `ms' milliseconds.  Any thread. */
bool pc_tuning_advisor_alive(unsigned ms = 250);

#endif /* !_WIN32 */

#endif /* GAME_APP_PC_TUNING_ADVISOR_H */
