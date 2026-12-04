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
 * does not know), DIRT on a dirt course, else the course's base label (the
 * label without "r_").  It is resolved again only when the car, its
 * carCode or the event change.
 *
 * [Debug] TuningAdvisorLog=on (platform/settings.h) writes it to the log
 * as it changes, and on each change of menu page ("PC: tuning: car <name>
 * (<carCode>) event <code> course <label> kind <n> reverse <0|1> profile
 * <profile> page <page>", or "event none profile GENERAL"). */
#ifndef GAME_APP_PC_TUNING_ADVISOR_H
#define GAME_APP_PC_TUNING_ADVISOR_H

#ifndef _WIN32

namespace gt2k_menu {
class GtmodeControl;
}

/* GtmodeControl::waitFrame, after the frame: the heartbeat, then the car,
 * the event and the course resolved again if they changed. */
void pc_tuning_advisor_frame(gt2k_menu::GtmodeControl *ctl);

/* The heartbeat: the monotonic milliseconds of the last GT mode menu frame
 * (0: none yet).  Any thread. */
unsigned long long pc_tuning_advisor_heartbeat_ms();

/* A GT mode menu frame ran in the last `ms' milliseconds.  Any thread. */
bool pc_tuning_advisor_alive(unsigned ms = 250);

#endif /* !_WIN32 */

#endif /* GAME_APP_PC_TUNING_ADVISOR_H */
