/* autopilot.h - the autopilot's switch: whether the player wants the
 * computer to drive their car (game/app/pc_autopilot.h does the driving).
 * Linux only (the file is in the Linux build's list alone).  No Windows
 * headers.
 *
 * The request is the interface's state, not the race's: the race reads it
 * once a frame for player 1's live input and records it with the frame
 * (CarInput.flags CAR_INPUT_AUTOPILOT), so a replay runs from the record,
 * never from here.  It lasts between races of a session and is never saved
 * (the game always starts with it off).  Any thread. */
#pragma once

namespace autopilot {

/* The game: a race begins (on) / ends (off). */
void race(bool on);
/* In a race (between race(true) and race(false)). */
bool in_race();
/* The request, on or off. */
void set_wanted(bool on);
bool wanted();
/* The window thread: the hotkey went down - the request turned over (in a
 * race only). */
void key();

} // namespace autopilot
