/* tuning_osd.h - the tuning advisor's panel (game/app/pc_tuning_advisor.h
 * computes what it shows).  Linux only (the file is in the Linux build's
 * list alone).  No Windows headers.
 *
 * Drawn with the panels (platform/overlay.h) in their 5 x 7 font, in the
 * middle of the picture, before the settings menu (which covers it), while
 * it is open: a header (the car in use, its power, weight and kg/PS, the
 * credits, the event and the course the analysis is based on), the tabs BUY
 * and SETTINGS, the BUY tab's filter row ("[X] BALANCE  [X] EVENT  [X]
 * VALUE FOR MONEY") and the chosen tab's lines.  The game's thread publishes
 * the strings (already translated) and a heartbeat on each GT mode menu
 * frame; with no heartbeat for a quarter of a second (a race, a demo, the
 * arcade menus) the open panel is only a notice that it is unavailable.
 *
 * [Debug] TuningAdvisorLog=on (platform/settings.h) logs the panel's
 * changes between drawn and unavailable ("PC: tuning panel: ...").
 * [Debug] TuningAdvisorShow=on opens it at the first heartbeat (read then,
 * once), drawn only: it takes no keys.
 *
 * Its hotkey ([Hotkeys] TuningAdvisor, H; [Game] TuningAdvisor=on) opens
 * and closes it wherever the GT mode's menu frames run (the title's page
 * too, which is the same menu control); elsewhere, or with the option off,
 * the key only says so.  Opened by the key, the panel takes every key that
 * is not a hotkey and the controllers stay at rest (holds_input): Tab the
 * tab, Left and Right too on the BUY tab, while on the SETTINGS tab they step
 * its PROFILE line (pc_tuning_advisor_request 3 and 4); Up, Down, Page Up
 * and Page Down scroll ([Debug] TuningAdvisorLog=on logs "PC: tuning panel:
 * list buy|settings lines <a> to <b> of <n> [top] [end]"); on the BUY tab
 * 1 and 2 turn EVENT and VALUE FOR MONEY over and Space steps through the
 * four states ([Game] TuningAdvisorFilters); on the SETTINGS tab A or Enter
 * asks "APPLY ...? ENTER YES / ESC NO" (Enter applies the proposals, Esc or
 * Backspace only cancel the question and leave the panel open; the other
 * keys wait) and U undoes the last apply, both sent to the game's thread
 * (pc_tuning_advisor_request, game/app/pc_tuning_advisor.h); otherwise Esc
 * and Backspace close it. */
#pragma once

#include <string>
#include <vector>

struct ID3D11RenderTargetView;

namespace tuning_osd {

enum Tab { kTabBuy, kTabSettings, kTabCount };

/* The game's thread, each GT mode menu frame: the heartbeat. */
void beat();
/* The game's thread: what the panel shows, kept until published again -
 * the header's lines and each tab's (translated, upper case). */
void publish(const std::vector<std::string> &header, const std::vector<std::string> &buy,
             const std::vector<std::string> &settings);
/* The optional filters of the BUY tab's row (BALANCE is always on). */
void set_filters(bool event, bool value);

/* The hotkey (the window's thread): opens or closes the panel, or says why
 * it does not open. */
void hotkey();
/* The window's thread, while holds_input(): a key going down. */
void key(int vk, bool repeat);
/* Whether the panel was opened by its key (it takes the keys and the
 * controllers).  Any thread. */
bool holds_input();

/* Whether the panel is open (set_open(false) closes it, the key's too); the
 * tab shown.  Any thread. */
void set_open(bool open);
bool open();
void set_tab(int tab);
int tab();

/* The panel over the picture (the present, as the other overlays). */
void present(ID3D11RenderTargetView *backbuffer);

} // namespace tuning_osd
