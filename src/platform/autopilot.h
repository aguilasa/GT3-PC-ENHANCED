/* autopilot.h - the autopilot's switch: whether the player wants the
 * computer to drive their car (game/app/pc_autopilot.h does the driving).
 * Linux only (the file is in the Linux build's list alone).  No Windows
 * headers.
 *
 * The request is the interface's state, not the race's: the race reads it
 * once a frame for player 1's live input and records it with the frame
 * (CarInput.flags CAR_INPUT_AUTOPILOT), so a replay runs from the record,
 * never from here.  It lasts between races of a session and is never saved
 * (the game always starts with it off).  Any thread.
 *
 * The badge: "AUTOPILOT" (the F2 menu's GAME > AUTOPILOT, translated) at
 * the top right of the picture while the car of the race's current view is
 * driven by the autopilot, live and in a replay
 * (there the replayed state: the recorded frames take and give back the
 * car).  The race publishes it each frame it runs (view); a race that is
 * paused, over or not running (the menus) publishes nothing, and the badge
 * goes after a quarter of a second; an attract demo publishes "off". */
#pragma once

struct ID3D11RenderTargetView;

namespace autopilot {

/* The game: a race begins (on) / ends (off) - RacePS2Base's constructor
 * and destructor (game/race/core/T130), a replay's and a demo's too. */
void race(bool on);
/* In a race (between race(true) and race(false)). */
bool in_race();
/* The request, on or off. */
void set_wanted(bool on);
bool wanted();
/* The window thread: the hotkey went down ([Hotkeys] Autopilot, P by
 * default: platform/sdl/window_sdl.cpp, which says the new state over the
 * picture) - the request turned over (in a race only).  The F2 menu's GAME
 * > AUTOPILOT shows and sets the same request (set_wanted). */
void key();

/* The race's thread, each frame a car's input is read: whether the
 * autopilot drives the car of the current view (its take, not the
 * request). */
void view(bool driven);
/* The badge over the picture (the present, as the other overlays). */
void present(ID3D11RenderTargetView *backbuffer);

} // namespace autopilot
