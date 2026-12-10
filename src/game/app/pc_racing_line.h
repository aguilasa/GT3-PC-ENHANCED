/* pc_racing_line.h - PC: the racing line on the road, a thin strip ahead of
 * the car of the view.  No original: new PC code.
 *
 * The strip follows line 6 of the course's enemy lines (the racing line the
 * computer drivers follow, T368): kSamples points from 2 m to 120 m ahead
 * of the car's lap distance, 2 m apart, each found by line_point_at (T371)
 * from the node the previous one returned, turned from the lines' space
 * (x, y) into the view's (x, height, -y) at the road's height under it (the
 * runway query from the runway sector of the point before, else of its line
 * node: the line's own height, interpolated between its nodes, is a metre
 * off the road on a banked turn and metres on a hilly dirt course), and
 * widened into a left and a right vertex perpendicular to the way the strip
 * runs there, a few centimetres above the road.  A course whose line 6 is
 * empty (lines_prepare clears its slot) has no strip; line 6 is read
 * directly, never through lines_select (which would give line 1 or 2 in its
 * place).
 *
 * [Debug] RacingLineLog=on writes the strip into gt3pc.log: for every
 * kLogEvery-th frame of a view, a "racing line: frame" line (the car, its
 * lap distance, its view position, the ground under it and the road probed
 * there, the line point at its own distance, the first sample) and then one
 * "racing line: sample" line for each sample (its distance, its point, how
 * its road height was found, the line's own height there, the two
 * vertices); once for a course, line 6's nodes ("racing line: node").
 *
 * The target speed: for each node of line 6, the speed the computer driver
 * would give the car of the view there, worked out from a copy of the car's
 * computer driver (its parameters, line 6) and never written back: the
 * corner speed of the segment the node starts (ai_corner_speed, T364: the
 * radius, the bank, the surface, the node's speedAdj, the car's grip; the
 * top speed on a straight), lowered so that the car can still brake to the
 * next node's target with the braking ai_brake_factor (T366) counts on (the
 * car's brakes or its front grip, the node's pitch and brakeAdj, the
 * driver's brakeScale), carried backwards round the lap.  Each sample has
 * its own (the same braking from its distance to the next node).  The log
 * adds "racing line: target" lines (each node's corner and target speed,
 * once for a course and car), the car's speed and its target to each frame
 * line and its target and colour to each sample line, all in km/h.
 *
 * [Graphics] RacingLine=on (settings::racing_line, the F2 menu's
 * GAME > HUD > RACING LINE) draws the strip: semi-transparent, each point
 * coloured by the car's speed now against its target speed there (red over
 * it: brake; yellow near it: coast; green under it: throttle; blue with no
 * target speeds), fading in over its first metres
 * and out over its last, depth tested against the course and the cars but
 * not writing depth, blended into the colour only (the frame's alpha, which
 * the effects after the cars read, is kept).  Only in a live race: not in a
 * replay, a demo (the attract demo, the race behind a menu), a race preview
 * (the licence's demonstration), the logger, the debug camera's view; the
 * rear-view mirror (drawn by its own pass after it) has none. */
#ifndef GAME_APP_PC_RACING_LINE_H
#define GAME_APP_PC_RACING_LINE_H

class RacePS2Base;
class CameraManager;

/* The strip for the current view of cm (its car: targetInfo.car[0]), after
 * the cars of RacePS2Base::drawView and, in split screen, of each
 * RacePS2Base::drawSubView (T131).  Returns at once when nothing
 * asks for it (the log off, the strip off or not shown in this view) and on
 * a course without line 6. */
void pc_racing_line_draw(RacePS2Base *race, CameraManager *cm);

/* The racing line's hotkey ([Hotkeys] RacingLine, T by default; both
 * windows' run_hotkey): the strip on / off (settings::set_racing_line, the
 * F2 menu's GAME > HUD > RACING LINE, saved as it is there), said over the
 * picture for 2 s in the F2 menu's own words (F12's message, platform/
 * osd.h).  The window's thread. */
void pc_racing_line_toggle();

#endif /* GAME_APP_PC_RACING_LINE_H */
