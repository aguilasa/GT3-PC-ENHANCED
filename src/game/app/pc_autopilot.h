/* pc_autopilot.h - PC (no original; Linux only: the whole module is left
 * out of the Windows build): the autopilot, the computer driving the
 * player's car in the middle of a race and giving it back.
 *
 * The game already hands a pad-driven car to its computer driver and back
 * (car_mode_computer / car_mode_driver, T341: the rolling start's run-up,
 * the finish, the pit): the car stays DRIVER_PAD (the licences' course-out
 * rule needs it) and only DynCarState.ctrlMode changes; the computer
 * driver of the player's car is set up at the start and kept in step while
 * the player drives, so it takes over within its line change (a second).
 * The HUD's "AUTO DRIVE" follows ctrlMode by itself.
 *
 * The request (platform/autopilot.h) reaches the race only through player
 * 1's live frame: RaceInput::read sets CAR_INPUT_AUTOPILOT in CarInput.flags
 * (pc_autopilot_input) and records it; a replay plays the bit back.  The
 * cars then act on the frame's bit alone (pc_autopilot_update, in
 * car_input_update for a pad-driven car, live and replayed alike), so a
 * replay takes and gives back the car at the same frames:
 * - taken when the bit is on, ctrlMode is CTRL_DRIVER, no pit stop runs
 *   (pitTimer 0), the car has not finished and the countdown is over
 *   (car_mode_computer; refused - no racing line - it is tried again the
 *   next frame).  A request made before the start waits so for the player
 *   to get the car (the countdown's end, a rolling start's line);
 * - given back when the bit is off, the autopilot took it (its latch),
 *   ctrlMode is CTRL_COMPUTER and the car has not finished
 *   (car_mode_driver): never a car the game gave the computer itself (the
 *   rolling start's run-up, the finish).
 * The latch and "the autopilot drove in this run" are per car, cleared by
 * DynCar_initialize (pc_autopilot_reset: every start and retry, and the
 * replay's own start).  The handicap rules (ai_apply_rules) are never
 * applied again: they multiply.
 *
 * The pace ([Game] AutopilotPace, the F2 menu's NORMAL / FAST) is read at
 * the race's start and recorded as CAR_INPUT_AUTOPILOT_FAST; FAST changes
 * the computer's AIParams of a race's car only: in a licence test the take
 * logs "PC: autopilot: pace fast ignored ..." and the test keeps its own
 * pace (pc_autopilot_license.h: its parameters' pace step, the gold path).
 * A test build (GT3PC_LICENSE_TUNING) also reads GT3PC_AUTOPILOT_PACE
 * (fast | normal) over the setting ("PC: autopilot: pace <p>
 * (GT3PC_AUTOPILOT_PACE)" at the race's start).
 *
 * [Debug] AutopilotToggle=<s>,<s>,... (platform/settings.h) turns the
 * request over at those seconds of each race, for tests without the key
 * (while it has a schedule it sets the request each frame: the hotkey's and
 * the F2 menu's changes last until the next frame only).
 *
 * The log: "PC: autopilot: on" / "off" (car, frame since the car's start,
 * seconds) as the live race takes and gives back a car, "request waits
 * for the car" once when the request finds the car not yet the player's
 * (its control mode, pit timer and the countdown's frames left), "PC:
 * autopilot (replay): ..." the same in a replay, "PC: autopilot: records
 * blocked: <what>" as a record of a run it drove is skipped
 * (pc_autopilot_used_this_run); with [Debug]
 * ReplaySync=on also each pad-driven car's ctrlMode as it is seen to
 * change at the start of a frame ("PC: autopilot: control: car C frame
 * F mode M"; F as above, the mode at frame 0 too), for comparing a race's
 * control modes. */
#ifndef GAME_APP_PC_AUTOPILOT_H
#define GAME_APP_PC_AUTOPILOT_H

#ifndef _WIN32

class RaceInput;
class CarInput;
class RaceCarState;

/* RaceInput::read (T413), a live frame after the pad and the wheel, before
 * it is recorded: CAR_INPUT_AUTOPILOT of player 1's frame from the request
 * (the toggle switch's schedule first, when it has one). */
void pc_autopilot_input(RaceInput *ri, CarInput *in);
/* car_input_update (T342), a pad-driven car's frame after its input is
 * read: takes or gives back the car by the frame's bit. */
void pc_autopilot_update(RaceCarState *car, const CarInput *in);
/* DynCar_initialize (T330): the car's autopilot state cleared. */
void pc_autopilot_reset(RaceCarState *car);
/* The autopilot drove car `carIndex' since its start (its run's records
 * are not the player's). */
bool pc_autopilot_used(int carIndex);
/* The autopilot drove the player's car (car 0) in this run: its records
 * are not kept.  The callers skip the lap record, the ghost offer, the
 * time / place / speed rankings and the licence ranking; the medals, the
 * prize money and the prize cars stay.  When it is so, logs "PC:
 * autopilot: records blocked: <what>" (the skipped record). */
bool pc_autopilot_used_this_run(const char *what);

#endif /* !_WIN32 */

#endif /* GAME_APP_PC_AUTOPILOT_H */
