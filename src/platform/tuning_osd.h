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
 * once). */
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

/* Whether the panel is open; the tab shown.  Any thread. */
void set_open(bool open);
bool open();
void set_tab(int tab);
int tab();

/* The panel over the picture (the present, as the other overlays). */
void present(ID3D11RenderTargetView *backbuffer);

} // namespace tuning_osd
