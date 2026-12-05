/* pc_racing_line.cpp - PC: the racing line on the road (pc_racing_line.h).
 * No original: new PC code. */
#include "libc.h"
#include "game/app/pc_racing_line.h"
#include "game/race/core/T130_race_ps2_base.h"        /* RacePS2Base (getReplayMode) */
#include "game/race/core/T121_race_entry.h"           /* RaceEntryCar::state */
#include "game/race/core/T153_race_course.h"          /* RaceCourse::getLapLength */
#include "game/camera/T383_camera_manager.h"          /* CameraManager::views, current */
#include "game/car/physics/T302_car_state.h"          /* RaceCarState, car_view_x / y / z, car_lap_distance */
#include "game/race/dynamics/T305_dynamics_conductor.h" /* DynamicsConductor::lines */
#include "game/race/ai/T368_enemy_lines.h"            /* CourseLines, EnemyLines, lines_ground_height */
#include "game/race/ai/T371_line_segment.h"           /* line_point_at */
#include "game/race/ai/T364_ai_corner_speed.h"        /* ai_corner_speed */
#include "game/race/dynamics/T361_drive_params.h"     /* AIDriver, AIParams */
#include "game/race/display/T279_meter_scale.h"       /* CarDynamics (maxSpeed, unk_E34, camberGrip, weight) */
#include "game/car/physics/T284_car_param.h"          /* CarDynamics_getTyre */
#include "game/car/physics/T296_car_drivetrain.h"     /* TyreData (surfaceGrip, loadCurve, peakPos) */
#include "game/sound/T288_car_sound.h"                /* DynCarState (speedX, flags), DYN_FLAG_COUNTED_GROUND */
#include "game/common/T321_curve_lookup.h"            /* curveLookup */
#include "game/race/core/T125_race_organization.h" /* RaceOrganization: backgroundMode, racePreviewMode, loggerMode */
#include "game/app/pc_debugcam.h"                     /* pc_debugcam_owns */
#include "engine/pgl/G001_flare.h"                    /* GsContext, gfx_alloc_tail, strip_*, gfx_* */
#include "platform/log.h"
#include "platform/osd.h"
#include "platform/settings.h"
#include "platform/ui_text.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* The drawing context (engine/pgl/pgl_port.h): its state is read to be put
 * back after the strip. */
extern "C" GsContext g_pglCtx;

namespace {

constexpr int kLineRacing = 6;              /* the racing line (LINE_RACING, car_input_internal.h) */
constexpr int kSamples = 60;                /* the strip's points */
constexpr f32 kFirst = 2.0f;                /* m ahead of the car: the first point */
constexpr f32 kStep = 2.0f;                 /* m between two points */
constexpr f32 kHalfWidth = 0.125f;          /* m: half the strip's width */
constexpr f32 kLift = 0.04f;                /* m above the road */
constexpr f32 kProbe = 1.0f;                /* m above a point: where a road height probe starts */
constexpr f32 kFarRoad = 1.5f;              /* m: a road found from every sector is taken this near the point before */
constexpr f32 kJump = 50.0f;                /* m: a lap distance moved more in a frame is a cut (a replay's) */
constexpr int kLogEvery = 6;                /* the log: every 6th frame of a view */
constexpr int kViews = 4;                   /* CameraManager::views */
constexpr int kStripVerts = 64;             /* a strip's vertices at most (VU1_MAX_VERTS) */
constexpr int kFadeIn = 4;                  /* samples from nothing to full at the near end (8 m) */
constexpr int kFadeOut = 15;                /* and back to nothing at the far end (30 m) */
constexpr int kMaxNodes = 256;              /* line 6's nodes the target speeds are worked out for, at most */
constexpr f32 kKmh = 3.6f;                  /* m/s -> km/h (the log) */
/* The strip's alpha at full (GS: 0x80 = opaque) and its colours (GS: R | G
 * << 8 | B << 16): where the car must brake (its speed over the point's
 * target), near the target (coasting), under it (throttle), and with no
 * target speeds (line 6 over kMaxNodes nodes). */
constexpr u32 kAlpha = 0x58;
constexpr u32 kBrakeRgb = 0xF0 | 0x28 << 8 | 0x20 << 16;
constexpr u32 kCoastRgb = 0xF8 | 0xD8 << 8 | 0x20 << 16;
constexpr u32 kThrottleRgb = 0x30 | 0xE0 << 8 | 0x40 << 16;
constexpr u32 kPlainRgb = 0x40 | 0xD8 << 8 | 0xFF << 16;
constexpr f32 kOver = 1.5f;                 /* m/s over a point's target: brake */
constexpr f32 kUnder = 3.0f;                /* m/s under it, or less: coast */

/* GsContext bits read to restore the state (engine/pgl/pgl_port.h). */
constexpr u16 kPrimTme = 0x010, kPrimAbe = 0x040;
constexpr u64 kTestAte = 1ull << 0, kTestDate = 1ull << 14;

/* One point of the strip: its lap distance, its centre in the view's space
 * (x, the road's height, -y), and its two vertices. */
struct Sample {
    f32 dist;
    int node;                               /* the line's node line_point_at returned (its segment's first) */
    int miss;                               /* the road probe (road_height): 0 / 1 found, 2 off the road */
    int taken;                              /* the probed road is the height (else the point before's) */
    f32 lineHeight;                         /* the line's own height there (between its nodes' road heights) */
    f32 target;                             /* the target speed there, m/s (0: none) */
    int colour;                             /* the Colour there */
    f32 centre[3];
    f32 left[3];
    f32 right[3];
};

struct ViewState {
    int hint;                               /* the node line_point_at returned for the first point */
    int sector;                             /* the runway sector the first point's road was found in */
    int hasFirst;                           /* firstHeight holds the last frame's first point's height */
    f32 firstHeight;
    unsigned frame;                         /* the view's frames (the log's frame number) */
    const RaceCarState *car;                /* the car of the last frame */
    f32 dist;                               /* its lap distance */
};

ViewState g_views[kViews] = {{0, -1, 0, 0.0f, 0, NULL, 0.0f}, {0, -1, 0, 0.0f, 0, NULL, 0.0f},
                             {0, -1, 0, 0.0f, 0, NULL, 0.0f}, {0, -1, 0, 0.0f, 0, NULL, 0.0f}};
Sample g_samples[kSamples];
/* The last course whose line 6 (or its lack) was logged: its lines and its
 * lap length (another course may be loaded at the same address). */
const EnemyLines *g_loggedLines;
f32 g_loggedLap;
/* Each view's car whose target speeds were logged for that course (NULL:
 * none). */
const RaceCarState *g_targetCar[kViews];

/* 1 the first time for a course (then remembered as the logged one); the
 * views' hints, which index that course's nodes and runway sectors, start
 * over. */
int first_for_course(const EnemyLines *lines, f32 lap)
{
    if (g_loggedLines == lines && g_loggedLap == lap)
        return 0;
    g_loggedLines = lines;
    g_loggedLap = lap;
    for (const RaceCarState *&c : g_targetCar)
        c = NULL;
    for (ViewState &v : g_views) {
        v.hint = 0;
        v.sector = -1;
        v.hasFirst = 0;
    }
    return 1;
}

/* The road height under (x, y) of the lines' space, probed from kProbe
 * above z.  The runway query searches the hint sector and its neighbours:
 * first *sector (the sector the last probe found), then the sector of the
 * line node `node', then every sector (it then takes the highest road under
 * the point).  *sector: the sector found; *miss: 0 found from a hint, 1
 * found from every sector, 2 off the road. */
f32 road_height(CourseLines *cl, int node, int *sector, f32 x, f32 y, f32 z, int *miss)
{
    const int hints[3] = {*sector, cl->data->line[kLineRacing]->node[node].sector, -1};
    for (int k = 0; k < 3; k++) {
        if (k < 2 && hints[k] < 0)
            continue;
        int found = hints[k], off = 0;
        const f32 h = lines_ground_height(cl->course, x, y, z + kProbe, &found, &off);
        if (off == 0) {
            *sector = found;
            *miss = k < 2 ? 0 : 1;
            return h;
        }
    }
    *miss = 2;
    return 0.0f;
}

/* The target speeds along line 6 for one car: for node n, the corner
 * speed of the segment it starts, the braking distance per (m/s)^2 of
 * slowing down for it, and its target (the corner speed, or less where the
 * next node's target needs braking from it).  m/s. */
struct Targets {
    int count;
    f32 corner[kMaxNodes];
    f32 perDv2[kMaxNodes];
    f32 speed[kMaxNodes];
};

Targets g_targets;

/* The braking distance per (m/s)^2 of slowing down for node n, as
 * ai_brake_factor (T366) counts it: the brakes' (unk_E34) or the front
 * grip's 1 / (2 mu g) on the node's surface (at half the weight per front
 * tyre width, the slip curve's peak, the camber; the front wheels' wear
 * unless on the pit area's ground), the longer, x (1 - sin pitch), x (1 +
 * brakeAdj / 100) (at least 0.1), x the driver's brakeScale when under 1.
 * The traffic's caution is left out.  Reads the car only. */
f32 brake_per_dv2(RaceCarState *car, const LineNode &node)
{
    CarDynamics *dyn = &car->params;
    const DynCarState *st = &car->st;
    const s8 surface = node.surface;
    TyreData *tyre = CarDynamics_getTyre(dyn, 0, surface);
    f32 grip = tyre->surfaceGrip[surface];
    grip *= curveLookup(&tyre->loadCurve, (dyn->weight * 0.5f) / dyn->gear.tyreWidth[0]);
    grip *= tyre->peakPos;
    grip *= dyn->camberGrip[0];
    const f32 g = (st->flags & DYN_FLAG_COUNTED_GROUND)
                      ? grip : grip * (st->wheel[0].wearGrip + st->wheel[1].wearGrip) * 0.5f;
    f32 per = dyn->unk_E34;
    if (g > 0.0f) {
        const f32 gripLimit = 1.0f / ((g + g) * 9.8f);
        if (per < gripLimit)
            per = gripLimit;
    }
    per *= 1.0f - sinf(node.pitch);
    f32 adj = (f32)((f32)node.brakeAdj * 0.01 + 1.0);
    if (adj < 0.1f)
        adj = 0.1f;
    per *= adj;
    if (car->ai.params.brakeScale < 1.0f)
        per *= car->ai.params.brakeScale;
    return per > 1e-6f ? per : 1e-6f;
}

/* m from lap distance d to node n's (ahead, round the lap). */
f32 ahead_to(const Line *line, int n, f32 d, f32 lap)
{
    f32 to = line->node[n].dist - d;
    while (to < 0.0f)
        to += lap;
    while (to > lap)
        to -= lap;
    return to;
}

/* The highest speed at `to' m before node n from which the car can still
 * slow down to its target there. */
f32 braking_speed(const Targets &t, int n, f32 to)
{
    return sqrtf(t.speed[n] * t.speed[n] + to / t.perDv2[n]);
}

/* Line 6's target speeds for car into *t.  The corner speeds come from
 * ai_corner_speed on a copy of the car's computer driver set on line 6 (the
 * function reads its driver and writes nothing; the copy keeps the car's
 * own driver as it is, whatever line it follows): a straight's is the top
 * speed, as ai_next_corner gives.  Then each node's target is held to the
 * speed from which the next node's target can be reached by braking,
 * backwards round the lap twice (the slowest node's target is its corner
 * speed, and every node is reached from it within a round).  No random
 * numbers, no
 * state of the race or its cars changed.  0: line 6 has more nodes than
 * kMaxNodes (no targets). */
int target_speeds(RaceCarState *car, CourseLines *cl, f32 lap, Targets *t)
{
    const Line *line = cl->data->line[kLineRacing];
    const int count = line->count;
    if (count <= 0 || count > kMaxNodes) {
        t->count = 0;
        return 0;
    }
    AIDriver ai = car->ai;                  /* a copy: the car's own driver is not touched */
    ai.car = car;
    ai.lines = cl;
    ai.line = kLineRacing;
    const f32 top = car->params.maxSpeed;
    for (int n = 0; n < count; n++) {
        t->corner[n] = line->node[n].kind == 0 ? top : ai_corner_speed(&ai, n);
        t->perDv2[n] = brake_per_dv2(car, line->node[n]);
        t->speed[n] = t->corner[n];
    }
    t->count = count;
    /* backwards round the lap, twice */
    for (int k = 0; k < 2 * count + 1; k++) {
        const int n = (count - 1) - k % count;
        const int next = n + 1 < count ? n + 1 : 0;
        const f32 v = braking_speed(*t, next, ahead_to(line, next, line->node[n].dist, lap));
        if (v < t->speed[n])
            t->speed[n] = v;
    }
    return 1;
}

/* The target speed at lap distance d: the corner speed of the segment d is
 * in (from the last node at or before it), or the speed from which the
 * next node's target can be reached, the lower. */
f32 target_at(const Targets &t, const Line *line, f32 d, f32 lap)
{
    int n = t.count - 1;                    /* before the first node: the last one's segment */
    for (int i = 0; i < t.count; i++) {
        if (line->node[i].dist <= d)
            n = i;
        else
            break;
    }
    const int next = n + 1 < t.count ? n + 1 : 0;
    const f32 v = braking_speed(t, next, ahead_to(line, next, d, lap));
    return v < t.corner[n] ? v : t.corner[n];
}

/* Line 6's target speeds for the car (km/h): each node's kind, lap
 * distance, radius, corner speed, braking distance per (km/h)^2 x 1000 and
 * target. */
void log_targets(const RaceCarState *car, CourseLines *cl, const Targets &t, int carIndex)
{
    const Line *line = cl->data->line[kLineRacing];
    pclog::write("racing line: targets for car %d: %d nodes, top %.1f km/h", carIndex, t.count,
                 car->params.maxSpeed * kKmh);
    for (int n = 0; n < t.count; n++) {
        const LineNode &nd = line->node[n];
        pclog::write("racing line: target %d kind %d dist %.3f radius %.3f corner %.1f brake %.3f target %.1f", n,
                     nd.kind, nd.dist, nd.radius, t.corner[n] * kKmh, t.perDv2[n] / (kKmh * kKmh) * 1000.0f,
                     t.speed[n] * kKmh);
    }
}

/* Line 6's nodes, once for a course: the index, kind, x / y / height
 * (the lines' space), lap distance, radius, heading and runway sector. */
void log_nodes(CourseLines *cl, f32 lap)
{
    const Line *line = cl->data->line[kLineRacing];
    pclog::write("racing line: line 6, %d nodes, lap %.3f", line->count, lap);
    for (int n = 0; n < line->count; n++) {
        const LineNode &nd = line->node[n];
        pclog::write("racing line: node %d kind %d x %.3f y %.3f h %.3f dist %.3f radius %.3f angle %.4f sector %d", n,
                     nd.kind, nd.x, nd.y, nd.height, nd.dist, nd.radius, nd.angle, nd.sector);
    }
}

const char *miss_text(int miss, int taken)
{
    return miss == 2 ? " miss" : miss == 1 ? (taken ? " far" : " far-kept") : "";
}

void log_frame(RacePS2Base *race, CameraManager *cm, RaceCarState *car, CourseLines *cl, ViewState *vs,
               f32 lap, f32 dist, f32 carTarget)
{
    const f32 vx = car_view_x(car, 0.0f), vy = car_view_y(car, 0.0f), vz = car_view_z(car, 0.0f);
    f32 ax = 0.0f, ay = 0.0f, ah = 0.0f;    /* the line at the car's own distance (lines' space) */
    const int atNode = line_point_at(cl, kLineRacing, vs->hint, dist, &ax, &ay, &ah);
    const f32 off = sqrtf((ax - vx) * (ax - vx) + (-ay - vz) * (-ay - vz));
    int sector = -1, missCar = 0;
    const f32 carRoad = road_height(cl, atNode >= 0 ? atNode : g_samples[0].node, &sector, vx, -vz, vy, &missCar);
    const Sample &s0 = g_samples[0];
    const f32 d0 = sqrtf((s0.centre[0] - vx) * (s0.centre[0] - vx) + (s0.centre[2] - vz) * (s0.centre[2] - vz));
    pclog::write("racing line: frame %u view %d car %d mode %d lap %.3f dist %.3f view %.3f %.3f %.3f "
                 "ground %.3f carroad %.3f%s atcar %.3f %.3f %.3f off %.3f s0 %.3f %.3f %.3f d0 %.3f "
                 "speed %.1f target %.1f",
                 vs->frame, cm->current, (int)cm->views[cm->current].targetInfo.index[0], race->getReplayMode(), lap,
                 dist, vx, vy, vz, car->viewGroundPos[1], carRoad, miss_text(missCar, 1), ax, ah, -ay, off,
                 s0.centre[0], s0.centre[1], s0.centre[2], d0, car->st.speedX * kKmh, carTarget * kKmh);
    for (int i = 0; i < kSamples; i++) {
        const Sample &s = g_samples[i];
        pclog::write("racing line: sample %u %d d %.3f p %.3f %.3f %.3f%s line %.3f l %.3f %.3f %.3f r %.3f %.3f %.3f "
                     "v %.1f c %c",
                     vs->frame, i, s.dist, s.centre[0], s.centre[1], s.centre[2], miss_text(s.miss, s.taken), s.lineHeight,
                     s.left[0], s.left[1], s.left[2], s.right[0], s.right[1], s.right[2], s.target * kKmh,
                     "-RYG"[s.colour]);
    }
}

/* What the car must do at a point of the strip, at its speed now. */
enum Colour { kPlain, kBrake, kCoast, kThrottle };

/* The colour of a point whose target speed is `target' for a car at
 * `speed' (m/s, both) whose top speed is `top': brake over the target by
 * more than kOver (the car could not slow down to the target ahead from
 * there), throttle under it by more than kUnder, else coast.  Not brake
 * where the target is the top speed (a straight: a car over it downhill
 * has nothing to brake for).  Plain with no target. */
int colour_at(f32 speed, f32 target, f32 top)
{
    if (!(target > 0.0f))
        return kPlain;
    if (speed > target + kOver && target < top - kOver)
        return kBrake;
    return speed < target - kUnder ? kThrottle : kCoast;
}

u32 colour_rgb(int colour)
{
    return colour == kBrake ? kBrakeRgb : colour == kCoast ? kCoastRgb : colour == kThrottle ? kThrottleRgb : kPlainRgb;
}

/* The strip is drawn in this view: a live race (not a replay, nor a demo:
 * the attract demo, the race behind a menu), no race preview (the licence's
 * demonstration), not the logger, not the debug camera's view. */
int shown(RacePS2Base *race, CameraManager *cm)
{
    const RaceOrganization &org = race->getOrganization();
    return race->getReplayMode() == RACE_LIVE && org.backgroundMode == 0 && org.racePreviewMode == 0 &&
           org.loggerMode == 0 && !pc_debugcam_owns(cm->current);
}

/* The strip: the samples' left and right vertices in turn (a triangle
 * strip), each pair in its sample's colour, in buffers of gfx_alloc_tail
 * (read when the frame is drawn), cut into strips of kStripVerts at most,
 * each starting on the last pair of the one before.  Its alpha rises over the first kFadeIn samples and falls
 * over the last kFadeOut.  Drawn under the view's matrix, as the cars:
 * depth tested but not written (the cars and the course behind keep their
 * depth), blended by its alpha into the colour alone (the frame's alpha,
 * which the cars left for the effects after them, is kept), no texture, no
 * culling, the fog as the course left it; the state is put back after. */
void draw_strip()
{
    constexpr int n = kSamples * 2;
    PrimVertex *xyz = (PrimVertex *)gfx_alloc_tail((n * (int)sizeof(PrimVertex) + 15) / 16);
    u32 *rgba = (u32 *)gfx_alloc_tail((n * 4 + 15) / 16);
    for (int i = 0; i < kSamples; i++) {
        const Sample &s = g_samples[i];
        f32 f = 1.0f;
        if (i < kFadeIn)
            f = (f32)(i + 1) / (f32)(kFadeIn + 1);
        if (kSamples - 1 - i < kFadeOut)
            f = fminf(f, (f32)(kSamples - 1 - i) / (f32)kFadeOut);
        const u32 a = (u32)((f32)kAlpha * f + 0.5f);
        const u32 c = colour_rgb(s.colour) | a << 24;
        xyz[2 * i] = {s.left[0], s.left[1], s.left[2]};
        xyz[2 * i + 1] = {s.right[0], s.right[1], s.right[2]};
        rgba[2 * i] = c;
        rgba[2 * i + 1] = c;
    }

    /* the state before */
    const GsContext &ctx = g_pglCtx;
    const int wasTexture = (ctx.primAttr & kPrimTme) != 0, wasBlend = (ctx.primAttr & kPrimAbe) != 0;
    const int wasAlphaTest = (ctx.reg[GS_REG_TEST] & kTestAte) != 0;
    const int wasDestAlpha = (ctx.reg[GS_REG_TEST] & kTestDate) != 0;
    const int wasDepthTest = ctx.depthTest, wasDepthWrite = ctx.zMask == 0, wasCull = ctx.cullEnable;
    const u8 blendAbcd = (u8)(ctx.reg[GS_REG_ALPHA] & 0xFF), blendFix = (u8)(ctx.reg[GS_REG_ALPHA] >> 32);
    const u32 writeMask = ~(u32)(ctx.reg[GS_REG_FRAME] >> 32);

    gfx_enable(PGL_CAP_DEPTH_TEST);
    gfx_depth_mask(0);
    gfx_disable(PGL_CAP_TEXTURE);
    gfx_disable(PGL_CAP_ALPHA_TEST);
    gfx_disable(PGL_CAP_DEST_ALPHA);
    gfx_disable(PGL_CAP_CULL_FACE);
    gfx_enable(PGL_CAP_BLEND);
    gfx_blend_func(PGL_BLEND_ALPHA, 1.0f);
    gfx_set_frame_write_mask(0x00FFFFFFu);  /* (FRAME_WRITE_RGB) */
    strip_batch_begin();
    for (int first = 0; first + 2 < n; first += kStripVerts - 2) {
        const int count = n - first < kStripVerts ? n - first : kStripVerts;
        strip_draw(&xyz[first], NULL, &rgba[first], NULL, count);
    }
    strip_batch_end();

    /* back as it was */
    gfx_set_frame_write_mask(writeMask);
    gfx_blend_func_raw(blendAbcd, blendFix);
    if (!wasBlend)
        gfx_disable(PGL_CAP_BLEND);
    if (wasCull)
        gfx_enable(PGL_CAP_CULL_FACE);
    if (wasDestAlpha)
        gfx_enable(PGL_CAP_DEST_ALPHA);
    if (wasAlphaTest)
        gfx_enable(PGL_CAP_ALPHA_TEST);
    if (wasTexture)
        gfx_enable(PGL_CAP_TEXTURE);
    gfx_depth_mask(wasDepthWrite ? 1 : 0);
    if (!wasDepthTest)
        gfx_disable(PGL_CAP_DEPTH_TEST);
}

} // namespace

void pc_racing_line_draw(RacePS2Base *race, CameraManager *cm)
{
    const int logged = settings::debug_racing_line_log();
    const int drawn = settings::racing_line() && shown(race, cm);
    if (!logged && !drawn)
        return;
    if (cm->current < 0 || cm->current >= kViews)
        return;
    RaceEntryCar *entry = cm->views[cm->current].targetInfo.car[0];
    if (entry == NULL || entry->state == NULL)
        return;
    RaceCarState *car = entry->state;
    CourseLines *cl = &car->dc->lines;
    if (cl->course == NULL)
        return;
    const f32 lap = cl->course->getLapLength();
    if (cl->data == NULL || cl->data->line[kLineRacing] == NULL) {
        if (first_for_course(cl->data, lap) && logged)
            pclog::write("racing line: no line 6 on this course (lap %.3f): no strip", lap);
        return;
    }
    if (!(lap > 0.0f))
        return;
    ViewState *vs = &g_views[cm->current];
    if (first_for_course(cl->data, lap) && logged)
        log_nodes(cl, lap);

    /* the points: the car's lap distance (as drawCars, t 0) and on.  The
     * height is the road's under each point: the line's own, interpolated
     * between its nodes, leaves the road where the nodes are far apart (a
     * metre under it on a banked turn of the speedway, metres on the hills
     * of a dirt course).  A road found only from every sector (the highest
     * under the point: a bridge over it would do) is taken near the height
     * of the point before (the first point: of the last frame's first);
     * else, and off the road, the point before's height (none: the
     * line's own) */
    const f32 dist = car_lap_distance(car, 0.0f);
    f32 moved = fabsf(dist - vs->dist);
    if (moved > lap * 0.5f)
        moved = lap - moved;
    if (vs->car != car || moved > kJump) {  /* another car, or a cut: no point before */
        vs->sector = -1;
        vs->hasFirst = 0;
    }
    vs->car = car;
    vs->dist = dist;
    int hint = vs->hint;
    int sector = vs->sector;
    for (int i = 0; i < kSamples; i++) {
        f32 d = dist + kFirst + kStep * (f32)i;
        while (d >= lap)
            d -= lap;
        while (d < 0.0f)
            d += lap;
        f32 x = 0.0f, y = 0.0f, h = 0.0f;
        const int node = line_point_at(cl, kLineRacing, hint, d, &x, &y, &h);
        if (node < 0)
            return;                         /* (no segment: the line's nodes do not cover the lap) */
        hint = node;
        if (i == 0)
            vs->hint = node;
        Sample &s = g_samples[i];
        s.dist = d;
        s.node = node;
        s.lineHeight = h;
        int found = sector;
        const f32 road = road_height(cl, node, &found, x, y, h, &s.miss);
        const int hasRef = i > 0 || vs->hasFirst;
        const f32 ref = i > 0 ? g_samples[i - 1].centre[1] : vs->firstHeight;
        const int take = s.miss == 0 || (s.miss == 1 && (!hasRef || fabsf(road - ref) < kFarRoad));
        if (take)
            sector = found;
        s.taken = take;
        s.centre[0] = x;
        s.centre[1] = take ? road : hasRef ? ref : h;
        s.centre[2] = -y;
        if (i == 0) {
            vs->sector = take ? found : -1;
            vs->hasFirst = 1;
            vs->firstHeight = s.centre[1];
        }
    }

    /* the two sides: perpendicular to the way the strip runs at each point
     * (towards the next point; the last towards it from the one before) */
    for (int i = 0; i < kSamples; i++) {
        const Sample &a = g_samples[i < kSamples - 1 ? i : i - 1];
        const Sample &b = g_samples[i < kSamples - 1 ? i + 1 : i];
        f32 fx = b.centre[0] - a.centre[0], fz = b.centre[2] - a.centre[2];
        const f32 len = sqrtf(fx * fx + fz * fz);
        if (len > 1e-4f) {
            fx /= len;
            fz /= len;
        } else {
            fx = 0.0f;
            fz = 1.0f;
        }
        Sample &s = g_samples[i];
        const f32 sx = -fz * kHalfWidth, sz = fx * kHalfWidth;
        s.left[0] = s.centre[0] + sx;
        s.left[1] = s.centre[1] + kLift;
        s.left[2] = s.centre[2] + sz;
        s.right[0] = s.centre[0] - sx;
        s.right[1] = s.centre[1] + kLift;
        s.right[2] = s.centre[2] - sz;
    }

    /* the target speeds: line 6's nodes, each sample's (and its colour at
     * the car's speed now), the car's */
    const Line *line6 = cl->data->line[kLineRacing];
    const int hasTargets = target_speeds(car, cl, lap, &g_targets);
    for (int i = 0; i < kSamples; i++) {
        Sample &s = g_samples[i];
        s.target = hasTargets ? target_at(g_targets, line6, s.dist, lap) : 0.0f;
        s.colour = colour_at(car->st.speedX, s.target, car->params.maxSpeed);
    }
    const f32 carTarget = hasTargets ? target_at(g_targets, line6, dist, lap) : 0.0f;
    if (logged && g_targetCar[cm->current] != car) {
        g_targetCar[cm->current] = car;
        if (hasTargets)
            log_targets(car, cl, g_targets, (int)cm->views[cm->current].targetInfo.index[0]);
        else
            pclog::write("racing line: line 6 has %d nodes, over %d: no target speeds", line6->count, kMaxNodes);
    }

    if (drawn)
        draw_strip();
    if (vs->frame++ % kLogEvery == 0 && logged)
        log_frame(race, cm, car, cl, vs, lap, dist, carTarget);
}

void pc_racing_line_toggle()
{
    const bool on = !settings::racing_line();
    settings::set_racing_line(on);
    char text[96];
    snprintf(text, sizeof(text), "%s: %s", tr("RACING LINE"), on ? tr("ON") : tr("OFF"));
    osd::show(text);
}
