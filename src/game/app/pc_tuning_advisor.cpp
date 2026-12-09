/* pc_tuning_advisor.cpp - the tuning advisor's game-thread side
 * (pc_tuning_advisor.h).  No original: new PC code, Linux only. */
#ifndef _WIN32
#include "game/app/pc_tuning_advisor.h"
#include "game/save/T429_game_status.h"          /* getGameStatus, GameStatus (menu), MenuStatus, GarageCar */
#include "game/menu/gtmode/T043_gtmode_control.h"       /* GtmodeControl (pm: the current page) */
#include "game/data/T481_car_data_base.h"        /* g_002EBD88, nameToCode */
#include "game/data/T484_race_database.h"        /* RaceEvent, CourseRecord, COURSE_KIND_DIRT */
#include "game/data/T489_car_database.h"         /* check_regulation */
#include "game/data/T435_product_config.h"       /* product_config (the oil change's price) */
#include "game/data/T518_unit_settings.h"        /* g_002F59D8 (the shown power unit) */
#include "game/menu/gtmode/T045_reguration_result.h"    /* RegurationResult */
#include "game/car/model/T278_show_room_car.h"   /* ShowRoomCar (power, weight) */
#include "game/car/physics/T280_car_condition.h"  /* CarCondition (a rival's: a new car) */
#include "game/car/physics/T294_gear_auto.h"     /* gear_auto_ratios (the auto gear level applied) */
#include "game/menu/car_settings/T084_setting_checks.h" /* car_meets_event_regulations */
#include "game/app/pc_tuning_rules.h"
#include "game/app/pc_challenge.h"               /* pc_challenge_power (car decay) */
#include "game/app/pc_course_pick.h"             /* pc_course_hidden (the course randomizer) */
#include "platform/fpu.h"
#include "platform/log.h"
#include "platform/settings.h"
#include "platform/settings_menu.h"              /* notice */
#include "platform/tuning_osd.h"
#include "platform/ui_text.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

namespace {

std::atomic<unsigned long long> g_heartbeat{0};

/* What the analysis is based on. */
struct Context {
    const GarageCar *car = nullptr;     /* the car in use (NULL: none) */
    int carIndex = -1;                  /* its serial number (GarageCar::index) */
    u64 carCode = 0;
    char carName[0x80] = "";
    char event[0x40] = "";              /* MenuStatus::event ("" none) */
    bool known = false;                 /* the event's record and its course are in the database */
    char course[0x40] = "";             /* the course's label (db_course_name), "r_..." reversed */
    char courseName[0x80] = "";         /* its display name */
    int kind = 0;                       /* CourseRecord::kind (2 = dirt) */
    bool reverse = false;
    char profile[0x40] = "GENERAL";     /* GENERAL, DIRT or the course's base label */
    int hidden = 0;                     /* kHidden*: the race will not run on that course */
    int courseMode = 0;                 /* course_mode(): the settings the above was resolved with */
};

/* The course of the event selected is not known in the menus (plan, risks):
 * the course forcer puts the race on another course, the course randomizer
 * draws one when the race is entered (pc_course_pick.h).  The profile is
 * then the surface's: DIRT when the race stays on dirt, else GENERAL. */
enum { kHiddenNone, kHiddenRandomizer, kHiddenAnySurface, kHiddenForcer };

const char *hidden_name(int hidden)
{
    switch (hidden) {
    case kHiddenRandomizer: return "randomizer";
    case kHiddenAnySurface: return "randomizer-extended";
    case kHiddenForcer: return "forcer";
    default: return "-";
    }
}

/* The course settings as one number (a change resolves the event again). */
int course_mode()
{
    if (settings::course_forcer()) {
        char label[64];
        settings::forced_course(label, sizeof(label));
        unsigned h = 0;
        for (const char *p = label; *p != '\0'; p++)
            h = h * 31u + (unsigned char)*p;
        if (label[0] != '\0')
            return (int)(0x10000u | (h & 0xFFFFu));
    }
    return (int)settings::course_randomizer_mode();
}

Context g_ctx;
bool g_resolved;                        /* g_ctx was resolved once */
char g_page[0x40];                      /* the page of the last log line */
bool g_logPending;                      /* g_ctx changed since the last log line */
double g_ms;                            /* the milliseconds its last resolution took */
unsigned g_runs;                        /* purchase analyses run since the start */
bool g_logOn;                           /* [Debug] TuningAdvisorLog (the analysis' lines) */

/* Text is formatted in the default FPU mode (round to nearest): the game
 * thread runs in the EE's (round toward zero, platform/fpu.h), where printf
 * truncates "%.2f" (7.65625 would print 7.65).  The figures themselves are
 * still computed in the game's mode, before the call. */

/* An analysis line, with [Debug] TuningAdvisorLog=on only (the analysis
 * also runs for the panel alone). */
#define TLOG(...)                               \
    do {                                        \
        if (g_logOn) {                          \
            fpu::DefaultFpuMode tlogNearest;    \
            pclog::write(__VA_ARGS__);          \
        }                                       \
    } while (0)

/* A panel line: ui_text's trf in the default FPU mode.  Same name, so the
 * calls below stay trf("...", ...) for lang_sync's extraction; inside this
 * namespace it hides ::trf, and outside it the template is the better match
 * for any call with arguments. */
template <typename... Args>
std::string trf(const char *english, Args... args)
{
    fpu::DefaultFpuMode nearest;
    return ::trf(english, args...);
}

unsigned long long now_ms()
{
    return (unsigned long long)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void copy(char *dst, size_t size, const char *src)
{
    snprintf(dst, size, "%s", src != nullptr ? src : "");
}

/* The event and its course into ctx (the car's fields already set). */
void resolve_event(Context &ctx)
{
    ctx.known = false;
    ctx.course[0] = ctx.courseName[0] = '\0';
    ctx.kind = 0;
    ctx.reverse = false;
    ctx.hidden = kHiddenNone;
    copy(ctx.profile, sizeof(ctx.profile), "GENERAL");
    if (ctx.event[0] == '\0')
        return;
    const RaceEvent *ev = (const RaceEvent *)g_002EBD88.getRecord(CARDB_RACE, nameToCode(ctx.event));
    if (ev == nullptr)
        return;
    const CourseRecord *rec = (const CourseRecord *)g_002EBD88.getRecord(CARDB_COURSE, ev->course);
    if (rec == nullptr)
        return;
    ctx.known = true;
    copy(ctx.course, sizeof(ctx.course), g_002EBD88.getString(rec->name0A));
    copy(ctx.courseName, sizeof(ctx.courseName), g_002EBD88.getMultiByteString(rec->name0C));
    ctx.kind = rec->kind;
    ctx.reverse = strncmp(ctx.course, "r_", 2) == 0;

    /* the course not known: the forcer's (pc_course_force comes first), or
     * the randomizer's draw for a career event */
    char forced[64];
    settings::forced_course(forced, sizeof(forced));
    if (settings::course_forcer() && forced[0] != '\0') {
        /* a course of the database becomes the race's (its surface); a file
         * it does not have is read in place of the race's own course, which
         * keeps its kind */
        const CourseRecord *f = (const CourseRecord *)g_002EBD88.getRecord(CARDB_COURSE, nameToCode(forced));
        ctx.hidden = kHiddenForcer;
        copy(ctx.profile, sizeof(ctx.profile), (f != nullptr ? f->kind : ctx.kind) == COURSE_KIND_DIRT ? "DIRT" : "GENERAL");
        return;
    }
    if (pc_course_hidden(ctx.event) != 0) {
        /* on: a course of the event's discipline (the rally events' are the
         * dirt courses); extended: any surface */
        const bool any = settings::course_randomizer_mode() == settings::CourseRandomizer::extended;
        ctx.hidden = any ? kHiddenAnySurface : kHiddenRandomizer;
        copy(ctx.profile, sizeof(ctx.profile), !any && ctx.kind == COURSE_KIND_DIRT ? "DIRT" : "GENERAL");
        return;
    }
    if (ctx.kind == COURSE_KIND_DIRT)
        copy(ctx.profile, sizeof(ctx.profile), "DIRT");
    else
        copy(ctx.profile, sizeof(ctx.profile), ctx.reverse ? ctx.course + 2 : ctx.course);
}

void log_context(const Context &ctx, const char *page, double ms)
{
    char car[0xC0];
    if (ctx.car == nullptr)
        copy(car, sizeof(car), "none");
    else
        snprintf(car, sizeof(car), "%s (%016llX)", ctx.carName, (unsigned long long)ctx.carCode);
    fpu::DefaultFpuMode nearest;
    if (ctx.event[0] == '\0')
        pclog::write("PC: tuning: car %s event none profile %s page %s ms=%.3f analyses=%u", car, ctx.profile, page,
                     ms, g_runs);
    else if (!ctx.known)
        pclog::write("PC: tuning: car %s event %s unknown profile %s page %s ms=%.3f analyses=%u", car, ctx.event,
                     ctx.profile, page, ms, g_runs);
    else if (ctx.hidden != kHiddenNone)
        pclog::write("PC: tuning: car %s event %s course %s kind %d reverse %d course-hidden %s profile %s "
                     "(the surface's) page %s ms=%.3f analyses=%u",
                     car, ctx.event, ctx.course, ctx.kind, ctx.reverse ? 1 : 0, hidden_name(ctx.hidden),
                     ctx.profile, page, ms, g_runs);
    else
        pclog::write("PC: tuning: car %s event %s course %s kind %d reverse %d profile %s (\"%s\") page %s "
                     "ms=%.3f analyses=%u",
                     car, ctx.event, ctx.course, ctx.kind, ctx.reverse ? 1 : 0, ctx.profile, ctx.courseName,
                     page, ms, g_runs);
}

/* ---- the purchase analysis ----------------------------------------------
 * Every figure comes from a copy of the car in use (GarageCar::assign, as
 * text_ps_after in T036): fitPart resets the settings of the category and
 * a turbo kit and an NA tune put each other back to stock, so nothing is
 * ever fitted to the real car.  Power and weight of a copy come from a
 * ShowRoomCar set up with the copy's own condition, as GarageCar::getPower
 * (the tune shop's "PS after") does. */

const int kPowerUnitTag = 0x7073;      /* 'ps': ShowRoomCar::power's unit tag (not read) */
const int kPartBegin = 0x18;           /* CarSaveEquipments: the fitted part codes, brake .. wheel */
const int kPartEnd = 0xF0;

/* The four states of the optional filters (BALANCE is always on). */
struct FilterState {
    bool event;
    bool value;
    const char *name;
};
const FilterState kFilterStates[4] = {
    {true, true, "event,value"},
    {true, false, "event"},
    {false, true, "value"},
    {false, false, "none"},
};

struct Eval {
    int shown = 0;                      /* power in the shown unit (the tune shop's figure) */
    int ps = 0;                         /* power in PS */
    int kg = 0;                         /* weight */
    unsigned adjust = 0;                /* TuningAdjust bits */
};

struct Candidate {
    int part = 0;
    int category = -1;
    int price = 0;
    Eval after;
    int dShown = 0, dPS = 0, dKg = 0;
    unsigned unlocks = 0;               /* settings the part makes adjustable */
    unsigned regNew = 0;                /* regulation flags the part makes fail (event selected) */
    TuningPriority prio{};
    double gain = 0.0;                  /* PS + PS-equivalent of the weight */
    double score = 0.0;                 /* gain per 1000 credits */
};

/* The optional filters the player chose (BALANCE is always on): [Game]
 * TuningAdvisorFilters, which the panel's keys set.  The log shows the four
 * states anyway; the key holds the choice so that a change runs it again. */
const unsigned kFilterEvent = settings::kTuningFilterEvent, kFilterValue = settings::kTuningFilterValue;

/* The last analysis' key: it runs again only when one of these changes. */
struct AnalysisKey {
    const GarageCar *car = nullptr;
    int index = -1;
    u64 carCode = 0;
    u64 equip = 0, owned = 0;
    s64 money = 0;
    float oil = 0.0f;
    char event[0x40] = "";
    unsigned filters = 0;
    int decay = 0;                      /* car_decay(): the next race's power */
    int courseMode = 0;                 /* course_mode() */
    int laps = 0;                       /* the lap forcer's laps (0 off) */
    int pick = 0;                       /* the PROFILE line's choice (g_pick) */
};

/* The SETTINGS tab's PROFILE line, which Left and Right step through on the
 * panel (pc_tuning_advisor_request): AUTO (the event's course, Context::
 * profile), then each tarmac course of the database with a row of its own
 * in the profile table (its base label, in the database's order, once),
 * then GENERAL and DIRT; round.  The choice stays until it is changed (in
 * memory only); apply writes the profile chosen. */
struct PickCourse {
    std::string label;                  /* the base label (the profile's) */
    std::string name;                   /* the display name (the forward course's when there is one) */
};
std::vector<PickCourse> g_pickCourses;
bool g_pickListed;                      /* g_pickCourses was filled (the database loaded) */
int g_pick;                             /* 0 AUTO, 1 .. n a course, n + 1 GENERAL, n + 2 DIRT */
std::atomic<int> g_pickSteps{0};        /* Right +1, Left -1 since the last frame (the window's thread) */

void list_pick_courses()
{
    if (g_pickListed || g_002EBD88.db == NULL)
        return;
    g_pickListed = true;
    DataBlock *courses = g_002EBD88.getDataBlock(CARDB_COURSE);
    for (int i = 0; i < courses->numElements; i++) {
        const CourseRecord *rec = (const CourseRecord *)courses->getElement(i);
        const char *label = g_002EBD88.getString(rec->name0A);
        if (label == nullptr || rec->kind == COURSE_KIND_DIRT)
            continue;
        const bool reverse = strncmp(label, "r_", 2) == 0;
        const char *base = reverse ? label + 2 : label;
        bool found = false;
        const TuningProfile &p = tuning_profile(base, &found);
        if (!found || p.dirt || strcmp(base, "GENERAL") == 0 || strcmp(base, "DIRT") == 0)
            continue;
        const char *name = g_002EBD88.getMultiByteString(rec->name0C);
        auto at = std::find_if(g_pickCourses.begin(), g_pickCourses.end(),
                               [base](const PickCourse &c) { return c.label == base; });
        if (at == g_pickCourses.end())
            g_pickCourses.push_back({base, name != nullptr ? name : base});
        else if (!reverse && name != nullptr)
            at->name = name;
    }
}

int pick_count()
{
    return 1 + (int)g_pickCourses.size() + 2;
}

/* The profile's label for the choice (AUTO: the event's). */
const char *pick_label(const Context &ctx)
{
    const int n = (int)g_pickCourses.size();
    if (g_pick <= 0 || g_pick > n + 2)
        return ctx.profile;
    return g_pick <= n ? g_pickCourses[g_pick - 1].label.c_str() : g_pick == n + 1 ? "GENERAL" : "DIRT";
}

/* The steps asked since the last frame, taken (the game's thread). */
void take_pick_steps(const Context &ctx)
{
    const int steps = g_pickSteps.exchange(0);
    if (steps == 0)
        return;
    list_pick_courses();
    const int count = pick_count();
    g_pick = ((g_pick + steps) % count + count) % count;
    if (settings::debug_tuning_advisor_log())
        pclog::write("PC: tuning: profile pick %d/%d %s%s (steps %+d, auto %s)", g_pick, count,
                     g_pick == 0 ? "AUTO " : "", pick_label(ctx), steps, ctx.profile);
}

/* Car decay ([Challenges] CarDecay, pc_challenge.h): the power of the
 * player's car in the next GT mode race, hundredths of a percent (0: off).
 * A race entered passes a day first (T037), and the race takes the power of
 * that day. */
int car_decay()
{
    if (!settings::challenge(settings::Challenge::carDecay))
        return 0;
    const gt2k_game::GameStatus *gs = getGameStatus();
    return gs != nullptr ? pc_challenge_power(gs->getDay() + 1) : 0;
}

/* The power the car races with: ps less the car decay. */
int race_ps(int ps, int decay)
{
    return decay > 0 && decay < 10000 ? (int)((long long)ps * decay / 10000) : ps;
}

/* The event's rivals: each entry car set up as RaceDataBase::setupEntryCar
 * does (T484), on a CarEquipments of its own, its power and weight from a
 * ShowRoomCar in a new condition (as the grid order by power, T102).  An
 * estimate: the AI's boost and restrictor are not counted. */
struct Rivals {
    int count = 0;                      /* entry cars with a record */
    double best = 0.0;                  /* the lowest kg/PS */
    double median = 0.0;
    char bestName[0x80] = "";
    int bestPS = 0, bestKg = 0;
};

ShowRoomCar g_showroom;                 /* 0x1344 bytes: kept off the stack */
AnalysisKey g_key;
bool g_analysed;
bool g_noCarShown;                      /* the panel says there is no car in use */
/* The last analysis' panel strings (shown again after "no car"). */
struct PanelText {
    std::vector<std::string> header, buy, settings;
};
PanelText g_panel;

u64 fnv1a(const void *data, size_t size)
{
    const u8 *p = (const u8 *)data;
    u64 h = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < size; i++) {
        h ^= p[i];
        h *= 0x100000001B3ull;
    }
    return h;
}

u64 equip_hash(GarageCar &car)
{
    return fnv1a(static_cast<CarSaveEquipments *>(&car), sizeof(CarSaveEquipments));
}

u64 owned_hash(GarageCar &car)
{
    return fnv1a(car.partsOwned, sizeof(car.partsOwned));
}

Eval evaluate(GarageCar &car)
{
    Eval e;
    int rpm;
    g_showroom.SetupShowRoomCar(&car, &car.condition);
    e.shown = g_showroom.power(&rpm, kPowerUnitTag, 0);
    e.ps = g_showroom.pcPowerPS(&rpm, 0);
    e.kg = g_showroom.spec.weight;
    e.adjust = tuning_adjust_mask(car);
    return e;
}

unsigned regulation_flags(u64 event, GarageCar &car)
{
    RegurationResult r = check_regulation(event, &car);
    unsigned flags = 0;
    for (int i = 0; i < 7; i++)
        if (i != 2 && r.flags[i] != 0)  /* isOk ignores [2] */
            flags |= 1u << i;
    return flags;
}

bool same_parts(const GarageCar &a, const GarageCar &b)
{
    const u8 *pa = (const u8 *)static_cast<const CarSaveEquipments *>(&a);
    const u8 *pb = (const u8 *)static_cast<const CarSaveEquipments *>(&b);
    return memcmp(pa + kPartBegin, pb + kPartBegin, kPartEnd - kPartBegin) == 0;
}

/* Two parts that cannot both be bought for the plan: the same category, or
 * an NA tune and a turbo kit (fitPart puts the other back to stock). */
bool conflicts(int catA, int catB)
{
    if (catA == catB)
        return true;
    return (catA == CARDB_NA_TUNE && catB == CARDB_TURBINE) || (catA == CARDB_TURBINE && catB == CARDB_NA_TUNE);
}

const char *tier_name(int tier)
{
    switch (tier) {
    case TUNING_TIER_VALUE: return "value";
    case TUNING_TIER_UNLOCK: return "unlock";
    case TUNING_TIER_POWER: return "power";
    default: return "other";
    }
}

void regulation_text(unsigned flags, char *buf, size_t size)
{
    /* check_regulation's flags: [0] dirt tyres, [1] licence, [3] drive
     * train, [4] car list, [5] aspiration, [6] tuning */
    static const char *const names[7] = {"dirt-tires", "license", "", "drivetrain", "car-list", "aspiration",
                                         "tuning"};
    size_t n = 0;
    buf[0] = '\0';
    for (int i = 0; i < 7 && n < size; i++)
        if ((flags & (1u << i)) != 0)
            n += snprintf(buf + n, size - n, "%s%s", n > 0 ? "," : "", names[i]);
    if (buf[0] == '\0')
        snprintf(buf, size, "-");
}

Rivals rivals_of(u64 eventCode)
{
    Rivals r;
    const RaceEvent *ev = (const RaceEvent *)g_002EBD88.getRecord(CARDB_RACE, eventCode);
    if (ev == nullptr)
        return r;
    const u64 none = nameToCode("-");
    std::vector<double> ratios;
    CarEquipments rival;
    for (int i = 0; i < 0x20 && ev->entries[i] != none; i++) {
        const PresetCarRecord *preset =
            (const PresetCarRecord *)g_002EBD88.getRecord(CARDB_ENTRY_CAR, ev->entries[i]);
        if (preset == nullptr || rival.setPreset(preset) == 0)
            continue;
        rival.setColorCode(ev->entryColor[i]);
        rival.loadPresetSettings(preset);
        rival.presetCar = 1;
        CarCondition cond;              /* a new car */
        int rpm;
        g_showroom.SetupShowRoomCar(&rival, &cond);
        const int ps = g_showroom.pcPowerPS(&rpm, 0);
        const int kg = g_showroom.spec.weight;
        if (ps <= 0)
            continue;
        const double ratio = (double)kg / ps;
        char name[0x80];
        snprintf(name, sizeof(name), "%s %s", rival.getName1(), rival.getName2());
        size_t n = strlen(name);
        while (n > 0 && name[n - 1] == ' ')
            name[--n] = '\0';
        TLOG("PC: tuning: rival #%d %s %d PS %d kg kg/PS %.2f", i + 1, name, ps, kg, ratio);
        if (ratios.empty() || ratio < r.best) {
            r.best = ratio;
            r.bestPS = ps;
            r.bestKg = kg;
            copy(r.bestName, sizeof(r.bestName), name);
        }
        ratios.push_back(ratio);
    }
    r.count = (int)ratios.size();
    if (!ratios.empty()) {
        std::sort(ratios.begin(), ratios.end());
        const size_t m = ratios.size() / 2;
        r.median = ratios.size() % 2 != 0 ? ratios[m] : (ratios[m - 1] + ratios[m]) / 2.0;
    }
    return r;
}

/* The power the car needs, at its weight, to reach kg/PS `target'. */
int deficit_ps(int kg, int ps, double target)
{
    if (target <= 0.0 || kg <= 0)
        return 0;
    const double need = kg / target - ps;
    return need > 0.0 ? (int)(need + 0.999) : 0;
}

/* ---- the panel's strings (platform/tuning_osd.h) ------------------------ */

/* "43,100": credits as the game writes them */
std::string credits(long long v)
{
    char digits[32];
    snprintf(digits, sizeof(digits), "%lld", v < 0 ? -v : v);
    std::string out = v < 0 ? "-" : "";
    const size_t n = strlen(digits);
    for (size_t i = 0; i < n; i++) {
        if (i > 0 && (n - i) % 3 == 0)
            out += ',';
        out += digits[i];
    }
    return out;
}

std::string upper(const char *s)
{
    std::string out = s != nullptr ? s : "";
    for (char &c : out)
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
    return out;
}

/* The settings of a TuningAdjust mask, upper case, ", " between them. */
std::string adjust_list(unsigned mask)
{
    std::string out;
    for (int i = 0; i < TUNING_ADJ_COUNT; i++)
        if ((mask & (1u << i)) != 0)
            out += (out.empty() ? "" : ", ") + upper(tuning_adjust_name(i));
    return out;
}

/* The header: the car, its power, weight and kg/PS, the credits, the event
 * and the course. */
std::vector<std::string> panel_header(const Context &ctx, s64 money, int ps, int kg, int decay)
{
    std::vector<std::string> h;
    h.push_back(upper(ctx.carName));
    h.push_back(trf("%d PS   %d KG   %.2f KG/PS", ps, kg, ps > 0 ? (double)kg / ps : 0.0));
    if (decay > 0 && decay < 10000) {
        char share[16];
        snprintf(share, sizeof(share), "%d.%02d%%", decay / 100, decay % 100);
        h.push_back(trf("CAR DECAY: %d PS IN THE NEXT RACE (%s OF THE POWER)", race_ps(ps, decay), share));
    }
    h.push_back(trf("CREDITS  CR. %s", credits((long long)money).c_str()));
    if (ctx.event[0] == '\0')
        h.push_back(tr("NO EVENT SELECTED (GENERAL PROFILE)"));
    else if (!ctx.known)
        h.push_back(trf("EVENT %s - NOT IN THE DATABASE (GENERAL PROFILE)", upper(ctx.event).c_str()));
    else if (ctx.hidden == kHiddenForcer) {
        h.push_back(trf("EVENT %s - COURSE NOT KNOWN (PROFILE %s)", upper(ctx.event).c_str(), ctx.profile));
        h.push_back(tr("THE COURSE FORCER IS ON: THE RACE RUNS ON ANOTHER COURSE"));
    } else if (ctx.hidden != kHiddenNone) {
        h.push_back(trf("EVENT %s - COURSE NOT KNOWN (PROFILE %s)", upper(ctx.event).c_str(), ctx.profile));
        h.push_back(ctx.hidden == kHiddenAnySurface
                        ? tr("THE COURSE RANDOMIZER IS ON: ANY COURSE, ANY SURFACE")
                        : tr("THE COURSE RANDOMIZER IS ON: A COURSE OF THE SAME KIND"));
    } else
        h.push_back(trf("EVENT %s - %s (PROFILE %s)", upper(ctx.event).c_str(), upper(ctx.courseName).c_str(),
                        upper(ctx.profile).c_str()));
    return h;
}

/* A part's line: its price, power and weight change. */
std::string part_line(const char *lead, const Candidate &c)
{
    return trf("%s%s  CR. %s  %+d PS  %+d KG", lead, upper(tuning_part_name(c.part)).c_str(),
               credits(c.price).c_str(), c.dPS, c.dKg);
}

/* The SETTINGS tab's proposals (pc_tuning_rules.h) on the copy `car' of the
 * car in use, by the profile of its PROFILE line (g_pick): AUTO the event's
 * course (GENERAL without an event or a row for the course, DIRT on dirt),
 * or the course, GENERAL or DIRT chosen.  The log gets a "settings" line
 * (the profile, the adjustable and the locked settings) and a "setting"
 * line per adjustable setting, with its value now, the proposal and the
 * range; locked settings are in neither the log nor the panel. */
std::vector<std::string> settings_tab(GarageCar &car, const Context &ctx, unsigned adjust)
{
    bool found = false;
    const TuningProfile &prof = tuning_profile(pick_label(ctx), &found);
    const int pickN = (int)g_pickCourses.size();
    TuningSetting list[64];
    const int n = tuning_settings(car, prof, list, (int)(sizeof(list) / sizeof(list[0])));

    char adjustable[0x100], locked[0x100];
    tuning_adjust_text(adjust, adjustable, sizeof(adjustable));
    tuning_adjust_text(~adjust & ((1u << TUNING_ADJ_COUNT) - 1), locked, sizeof(locked));
    TLOG("PC: tuning: settings car %s (%016llX) profile %s (%s) course %s adjustable %s locked %s lines %d",
         ctx.carName, (unsigned long long)ctx.carCode, prof.label,
         g_pick != 0            ? "picked on the panel"
         : ctx.event[0] == '\0' ? "auto: no event"
                              : !ctx.known ? "auto: event not in the database"
                              : ctx.hidden != kHiddenNone ? "auto: course not known, the surface's"
                              : prof.dirt  ? "auto: a dirt course"
                              : found      ? "auto: the course's row"
                                           : "auto: no row for the course",
         ctx.known ? ctx.course : "-", adjustable, locked, n);

    std::vector<std::string> tab;
    if (g_pick > 0 && g_pick <= pickN)
        tab.push_back(trf("PROFILE: %s - %s", upper(prof.label).c_str(),
                          upper(g_pickCourses[g_pick - 1].name.c_str()).c_str()));
    else if (g_pick == pickN + 1)
        tab.push_back(tr("PROFILE: GENERAL"));
    else if (g_pick == pickN + 2)
        tab.push_back(tr("PROFILE: DIRT"));
    else if (ctx.event[0] == '\0' || !ctx.known)
        tab.push_back(tr("PROFILE: AUTO - GENERAL (NO EVENT)"));
    else if (ctx.hidden != kHiddenNone)
        tab.push_back(trf("PROFILE: AUTO - %s (COURSE NOT KNOWN)", upper(prof.label).c_str()));
    else if (prof.dirt)
        tab.push_back(trf("PROFILE: AUTO - DIRT (%s)", upper(ctx.course).c_str()));
    else if (found)
        tab.push_back(trf("PROFILE: AUTO - %s", upper(prof.label).c_str()));
    else
        tab.push_back(trf("PROFILE: AUTO - GENERAL (NO TABLE FOR %s)", upper(ctx.course).c_str()));
    for (int i = 0; i < n; i++) {
        const TuningSetting &s = list[i];
        char cur[24], sug[24], lo[24], hi[24];
        tuning_setting_text(s, s.cur, cur, sizeof(cur));
        tuning_setting_text(s, s.sug, sug, sizeof(sug));
        tuning_setting_text(s, s.lo, lo, sizeof(lo));
        tuning_setting_text(s, s.hi, hi, sizeof(hi));
        TLOG("PC: tuning: setting %s %s cur=%d sug=%d lo=%d hi=%d shown %s -> %s (%s .. %s) profile %s",
             tuning_adjust_name(s.adjust), s.key, s.cur, s.sug, s.lo, s.hi, cur, sug, lo, hi, prof.label);
        tab.push_back(trf("%s  %s -> %s", tr(s.label), cur, sug));
    }
    if (n == 0)
        tab.push_back(tr("NOTHING TO ADJUST WITH THE FITTED PARTS"));
    return tab;
}

/* The BUY tab's lines for the event, at its top (EVENT filter): what it
 * requires, the rules the car breaks, the parts it does not allow, the
 * rivals and the tyres by its length. */
const unsigned kRegDirtTires = 1u << 0, kRegAspiration = 1u << 5;

/* One sentence per rule the car breaks (check_regulation's flags; the
 * dirt tyres have their own line). */
void broken_rules(const RaceEvent *ev, unsigned flags, std::vector<std::string> &out)
{
    const char *lead = "     ";
    if ((flags & (1u << 1)) != 0)
        out.push_back(lead + std::string(tr("THE EVENT NEEDS A LICENSE NOT YET EARNED")));
    if ((flags & (1u << 3)) != 0)
        out.push_back(lead + std::string(tr("THE CAR HAS ANOTHER DRIVE TRAIN THAN THE EVENT ALLOWS")));
    if ((flags & (1u << 4)) != 0)
        out.push_back(lead + std::string(tr("THE CAR IS NOT IN THE EVENT LIST OF CARS")));
    if ((flags & kRegAspiration) != 0)
        out.push_back(lead + std::string(ev->needAspiration == NEED_ASPIRATION_NA
                                             ? tr("THE CAR IS TURBO: THE EVENT IS FOR NA CARS ONLY")
                                             : tr("THE CAR IS NA: THE EVENT IS FOR TURBO CARS ONLY")));
    if ((flags & (1u << 6)) != 0)
        out.push_back(lead + std::string(ev->needTuning == NEED_TUNING_NORMAL ? tr("THE EVENT IS FOR CARS NOT TUNED")
                                         : ev->needTuning == NEED_TUNING_RACING
                                             ? tr("THE EVENT IS FOR RACING CARS ONLY")
                                             : tr("THE EVENT IS FOR TUNED CARS ONLY")));
}

/* "RACING SOFT TIRES": a front tyre's name without its " (F)" */
std::string tire_name(int part)
{
    std::string n = upper(tuning_part_name(part));
    const size_t at = n.rfind(" (F)");
    return at != std::string::npos ? n.substr(0, at) : n;
}

/* The tyres by the race's length (plan 2, item 6): soft up to 5 laps,
 * medium or hard from 10 laps and in the endurance races (a time limit),
 * soft or medium between.  Each with its price, or owned. */
void tires_by_length(GarageCar &real, const RaceEvent *ev, std::vector<std::string> &out)
{
    const int laps = settings::lap_forcer() ? settings::forced_laps() : ev->numberOfLaps;
    const bool endurance = ev->limitTime != 0;
    if (!endurance && laps <= 0)
        return;
    int parts[2] = {0, 0};
    const char *advice;
    if (endurance || laps >= 10) {
        parts[0] = PART_FRONT_TIRE + 5;         /* Racing Medium */
        parts[1] = PART_FRONT_TIRE + 3;         /* Racing Hard */
        advice = "medium-or-hard";
    } else if (laps <= 5) {
        parts[0] = PART_FRONT_TIRE + 7;         /* Racing Soft */
        advice = "soft";
    } else {
        parts[0] = PART_FRONT_TIRE + 7;
        parts[1] = PART_FRONT_TIRE + 5;
        advice = "soft-or-medium";
    }
    if (endurance)
        out.push_back(laps <= 0 ? tr("TIRES FOR AN ENDURANCE RACE: MEDIUM OR HARD")
                                : trf("TIRES FOR AN ENDURANCE RACE OF %d LAPS: MEDIUM OR HARD", laps));
    else if (laps >= 10)
        out.push_back(trf("TIRES FOR %d LAPS: MEDIUM OR HARD", laps));
    else if (laps <= 5)
        out.push_back(trf("TIRES FOR %d LAPS: SOFT", laps));
    else
        out.push_back(trf("TIRES FOR %d LAPS: SOFT OR MEDIUM", laps));
    char shown[0x80];
    size_t n = 0;
    shown[0] = '\0';
    for (int part : parts) {
        if (part == 0 || real.partExists(part) == 0)
            continue;
        const int price = real.getPartPrice(part);
        const bool owned = real.hasPart(part) != 0;
        if (owned)
            out.push_back("     " + trf("%s  (OWNED)", tire_name(part).c_str()));
        else
            out.push_back("     " + trf("%s  CR. %s", tire_name(part).c_str(), credits(price).c_str()));
        if (n < sizeof(shown))
            n += snprintf(shown + n, sizeof(shown) - n, " %s(0x%02X)=%s", tuning_part_name(part), part,
                          owned ? "owned" : std::to_string(price).c_str());
    }
    TLOG("PC: tuning: tires laps=%d endurance=%d%s advice %s:%s", laps, endurance ? 1 : 0,
         settings::lap_forcer() ? " (lap forcer)" : "", advice, shown[0] != '\0' ? shown : " -");
}

void analyse(GarageCar *real, const Context &ctx, s64 money, int decay)
{
    const auto t0 = std::chrono::steady_clock::now();
    g_runs++;
    const u64 equipBefore = equip_hash(*real);
    const u64 ownedBefore = owned_hash(*real);
    const char *unit = g_002F59D8.powerName();
    const bool event = ctx.event[0] != '\0' && ctx.known;
    const u64 eventCode = event ? nameToCode(ctx.event) : 0;
    const RaceEvent *ev = event ? (const RaceEvent *)g_002EBD88.getRecord(CARDB_RACE, eventCode) : nullptr;

    GarageCar base;
    base.assign(*real);
    const Eval b = evaluate(base);
    const unsigned regBase = event ? regulation_flags(eventCode, base) : 0;
    /* the power the car races with (car decay) */
    const int racePS = race_ps(b.ps, decay);
    /* a kilogram off is worth what keeps the car's kg/PS: ps / kg PS */
    const double wP = 1.0;
    const double wW = b.kg > 0 ? (double)b.ps / b.kg : 0.0;

    std::vector<Candidate> cands;
    std::vector<Candidate> ownedUnfitted;
    for (int part = 0; part < PART_COUNT; part++) {
        if (tuning_is_tire(part) || real->partExists(part) == 0)
            continue;
        const int price = real->getPartPrice(part);
        if (price <= 0)
            continue;
        GarageCar copy;
        copy.assign(*real);
        copy.fitPart(part);
        if (same_parts(copy, base))
            continue;                   /* fitted already */
        Candidate c;
        c.part = part;
        c.category = real->getPartCategory(part);
        c.price = price;
        c.after = evaluate(copy);
        c.dShown = c.after.shown - b.shown;
        c.dPS = c.after.ps - b.ps;
        c.dKg = c.after.kg - b.kg;
        c.unlocks = c.after.adjust & ~b.adjust;
        c.regNew = event ? regulation_flags(eventCode, copy) & ~regBase : 0;
        /* a turbo kit for an NA-only event: on a turbo car the rule fails
         * already, the kit keeps it failing */
        if (ev != nullptr && ev->needAspiration == NEED_ASPIRATION_NA && c.category == CARDB_TURBINE)
            c.regNew |= kRegAspiration;
        c.prio = tuning_priority(part);
        c.gain = c.dPS * wP - c.dKg * wW;
        c.score = c.gain * 1000.0 / price;
        if (real->hasPart(part) != 0) {
            if (c.gain > 0.0 || c.unlocks != 0)
                ownedUnfitted.push_back(c);
        } else {
            cands.push_back(c);
        }
    }

    /* required by the event (EVENT filter): the dirt tyres of a needTire 9
     * race the car does not own (check_regulation's flag [0]) */
    Candidate required;
    bool hasRequired = false;
    if (event && (regBase & 1u) != 0 && real->partExists(PART_FRONT_TIRE_DIRT) != 0) {
        required.part = PART_FRONT_TIRE_DIRT;
        required.category = real->getPartCategory(PART_FRONT_TIRE_DIRT);
        required.price = real->getPartPrice(PART_FRONT_TIRE_DIRT);
        required.after = b;
        required.prio = tuning_priority(PART_FRONT_TIRE_DIRT);
        hasRequired = required.price > 0;
    }

    char regText[0x60];
    regulation_text(regBase, regText, sizeof(regText));
    TLOG("PC: tuning: analysis car %s (%016llX) %s money %lld power %d %s (%d PS) weight %d kg kg/PS %.2f "
         "event %s regulation %s candidates %zu wP=%.1f wW=%.3f decay=%d race-ps=%d",
         ctx.carName, (unsigned long long)ctx.carCode, real->isTurbo() != 0 ? "turbo" : "NA",
         (long long)money, b.shown, unit, b.ps, b.kg,
         b.ps > 0 ? (double)b.kg / b.ps : 0.0, event ? ctx.event : "none",
         event ? (regBase == 0 ? "ok" : regText) : "-", cands.size(), wP, wW, decay, racePS);
    TLOG("PC: tuning: real car before equip=%016llX owned=%016llX", (unsigned long long)equipBefore,
         (unsigned long long)ownedBefore);

    /* the event's rivals (EVENT filter) */
    double rivalsMs = 0.0;
    Rivals rv;
    if (event) {
        const auto r0 = std::chrono::steady_clock::now();
        rv = rivals_of(eventCode);
        rivalsMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - r0).count();
        /* the player's car as it races (car decay; the rivals keep theirs) */
        const double mine = racePS > 0 ? (double)b.kg / racePS : 0.0;
        if (rv.count == 0)
            TLOG("PC: tuning: rivals: none (event %s) player %.2f kg/PS", ctx.event, mine);
        else
            TLOG("PC: tuning: rivals: best %.2f median %.2f deficit %d PS player %.2f kg/PS "
                 "median-deficit %d PS n=%d best-car %s (%d PS %d kg) estimate ms=%.3f",
                 rv.best, rv.median, deficit_ps(b.kg, racePS, rv.best), mine,
                 deficit_ps(b.kg, racePS, rv.median), rv.count, rv.bestName, rv.bestPS, rv.bestKg, rivalsMs);
    }

    char unlocks[0x100];
    for (const Candidate &c : cands) {
        tuning_adjust_text(c.unlocks, unlocks, sizeof(unlocks));
        regulation_text(c.regNew, regText, sizeof(regText));
        TLOG("PC: tuning: cand %s (0x%02X) price=%d dPS=%+d dKg=%+d power %d->%d %s unlocks: %s reg=%s "
             "tier=%s score=%.3f%s%s",
             tuning_part_name(c.part), c.part, c.price, c.dPS, c.dKg, b.shown, c.after.shown, unit, unlocks,
             !event ? "-" : (c.regNew == 0 ? "ok" : regText), tier_name(c.prio.tier), c.score,
             c.price > money ? " over-balance" : "", c.prio.controlWarning ? " warn:control" : "");
    }
    for (const Candidate &c : ownedUnfitted) {
        tuning_adjust_text(c.unlocks, unlocks, sizeof(unlocks));
        TLOG("PC: tuning: owned-not-fitted %s (0x%02X) dPS=%+d dKg=%+d after=%d %s unlocks: %s "
             "(fit it on the Settings screen)",
             tuning_part_name(c.part), c.part, c.dPS, c.dKg, c.after.shown, unit, unlocks);
    }
    if (hasRequired)
        TLOG("PC: tuning: required %s (0x%02X) price=%d (the event needs them)%s",
             tuning_part_name(required.part), required.part, required.price,
             required.price > money ? " over-balance" : "");

    /* the oil change: its service price, the power of fresh oil */
    const int oilPrice = product_config()->servicePrice("oil_change");
    int oilPS = 0;
    {
        GarageCar copy;
        copy.assign(*real);
        copy.changeOil();
        const Eval o = evaluate(copy);
        oilPS = o.ps - b.ps;
        TLOG("PC: tuning: oil-change price=%d dPS=%+d after=%d %s oil-dirt=%.3f", oilPrice, oilPS, o.shown, unit,
             (double)real->getOilDirt());
    }

    /* the panel: the BUY tab for the filters the player chose */
    const unsigned chosen = settings::tuning_advisor_filters();
    const bool panelEvent = (chosen & kFilterEvent) != 0, panelValue = (chosen & kFilterValue) != 0;
    std::vector<std::string> buy;
    if (panelEvent && event && ev != nullptr) {
        /* the event's section, at the top (plan 2, items 1, 2 and 6).  Dirt
         * tyres within the credits head the greedy list below ("1. ... REQUIRED
         * BY THE EVENT"); they show here only when that list cannot hold them
         * (not sold for the car, or more than the credits). */
        if ((regBase & kRegDirtTires) != 0 && !(hasRequired && required.price <= money)) {
            buy.push_back(tr("REQUIRED BY THE EVENT:"));
            if (real->partExists(PART_FRONT_TIRE_DIRT) == 0)
                buy.push_back("     " + trf("%s  (NOT SOLD FOR THIS CAR)", tire_name(PART_FRONT_TIRE_DIRT).c_str()));
            else {
                const int price = real->getPartPrice(PART_FRONT_TIRE_DIRT);
                buy.push_back("     " + trf("%s  CR. %s", tire_name(PART_FRONT_TIRE_DIRT).c_str(),
                                            credits(price).c_str()));
                if (price > money)
                    buy.push_back(std::string("     ") + tr("MORE THAN THE CREDITS"));
            }
        }
        if ((regBase & ~kRegDirtTires) != 0) {
            buy.push_back(tr("THE CAR DOES NOT MEET THE EVENT RULES:"));
            broken_rules(ev, regBase, buy);
        }
        bool header = false;
        for (const Candidate &c : cands) {
            if (c.regNew == 0)
                continue;
            if (!header)
                buy.push_back(tr("NOT ALLOWED IN THIS EVENT:"));
            header = true;
            buy.push_back("     " + trf("%s  CR. %s", upper(tuning_part_name(c.part)).c_str(), credits(c.price).c_str()));
        }
        if (rv.count == 1)
            buy.push_back(trf("RIVAL (ESTIMATE): %.2f KG/PS - ABOUT %d PS SHORT", rv.best,
                              deficit_ps(b.kg, racePS, rv.best)));
        else if (rv.count > 1)
            buy.push_back(trf("RIVALS (ESTIMATE): BEST %.2f  MEDIAN %.2f KG/PS - ABOUT %d PS SHORT OF THE BEST",
                              rv.best, rv.median, deficit_ps(b.kg, racePS, rv.best)));
        if (ev->needTire != NEED_TIRE_DIRT)
            tires_by_length(*real, ev, buy);
        buy.push_back("");
    } else if (event && ev != nullptr && ev->needTire != NEED_TIRE_DIRT && g_logOn) {
        std::vector<std::string> unused;       /* (the log's line alone) */
        tires_by_length(*real, ev, unused);
    }

    for (const FilterState &fs : kFilterStates) {
        const bool panel = fs.event == panelEvent && fs.value == panelValue;
        std::vector<const Candidate *> list;
        for (const Candidate &c : cands) {
            if (c.price > money)
                continue;               /* BALANCE */
            if (fs.value ? (c.gain <= 0.0 && c.prio.tier == TUNING_TIER_OTHER && c.unlocks == 0) : c.gain <= 0.0)
                continue;
            list.push_back(&c);
        }
        std::stable_sort(list.begin(), list.end(), [&](const Candidate *x, const Candidate *y) {
            if (fs.value) {
                if (x->prio.tier != y->prio.tier)
                    return x->prio.tier < y->prio.tier;
                if (x->prio.rank != y->prio.rank)
                    return x->prio.rank < y->prio.rank;
            }
            if (x->score != y->score)
                return x->score > y->score;
            if (x->price != y->price)
                return x->price < y->price;
            return x->part < y->part;
        });
        if (fs.event && hasRequired && required.price <= money)
            list.insert(list.begin(), &required);      /* EVENT: what the event needs, first */

        /* greedy: in that order, what fits in the money left */
        s64 left = money;
        std::vector<int> taken;         /* categories */
        GarageCar plan;
        plan.assign(*real);
        int picks = 0;
        char order[0x200];
        size_t on = 0;
        order[0] = '\0';
        for (size_t i = 0; i < list.size(); i++) {
            const Candidate &c = *list[i];
            const char *why = &c == &required ? "pick:required" : "pick";
            bool clash = false;
            for (int cat : taken)
                clash = clash || conflicts(cat, c.category);
            if (fs.event && c.regNew != 0)
                why = "skip:not-allowed-in-event";      /* EVENT: the regulation's mark */
            else if (clash)
                why = "skip:same-category";
            else if (c.price > left)
                why = "skip:money-left";
            if (why[0] == 'p') {
                left -= c.price;
                taken.push_back(c.category);
                plan.fitPart(c.part);
                picks++;
            }
            if (panel) {
                if (why[0] == 'p') {
                    char lead[16];
                    snprintf(lead, sizeof(lead), "%d. ", picks);
                    buy.push_back(part_line(lead, c));
                    if (&c == &required)
                        buy.push_back(std::string("     ") + tr("REQUIRED BY THE EVENT"));
                } else {
                    buy.push_back(part_line("-  ", c));
                    buy.push_back(std::string("     ") +
                                  tr(why[5] == 'n' ? N_("NOT ALLOWED IN THIS EVENT")
                                                   : why[5] == 's' ? N_("SAME KIND AS A PART ABOVE")
                                                                   : N_("OVER THE CREDITS LEFT")));
                }
                if (c.unlocks != 0)
                    buy.push_back(std::string("     ") + trf("UNLOCKS: %s", adjust_list(c.unlocks).c_str()));
                if (c.prio.controlWarning)
                    buy.push_back(std::string("     ") + tr("HARDER TO CONTROL"));
            }
            const int bonus = fs.value ? (TUNING_TIER_POWER - c.prio.tier) * 100 - c.prio.rank : 0;
            tuning_adjust_text(c.unlocks, unlocks, sizeof(unlocks));
            TLOG("PC: tuning: buy[%s] #%zu %s (0x%02X) price=%d dPS=%+d dKg=%+d unlocks: %s score=%.3f "
                 "bonus=%d %s left=%lld%s",
                 fs.name, i + 1, tuning_part_name(c.part), c.part, c.price, c.dPS, c.dKg, unlocks, c.score,
                 bonus, why, (long long)left, c.prio.controlWarning ? " warn:control" : "");
            if (on < sizeof(order))
                on += snprintf(order + on, sizeof(order) - on, "%s%02X", on > 0 ? "," : "", c.part);
        }
        const Eval p = evaluate(plan);
        if (panel) {
            if (list.empty())
                buy.push_back(tr("NOTHING TO BUY WITHIN THE CREDITS"));
            else
                buy.push_back(trf("PLAN: %d PART(S)  CR. %s  %d -> %d PS  %d -> %d KG", picks,
                                  credits((long long)(money - left)).c_str(), b.ps, p.ps, b.kg, p.kg));
        }
        TLOG("PC: tuning: order filters=%s n=%zu: %s", fs.name, list.size(), order[0] ? order : "-");
        TLOG("PC: tuning: plan filters=%s parts=%d cost=%lld left=%lld power %d->%d %s (%d->%d PS) "
             "weight %d->%d kg",
             fs.name, picks, (long long)(money - left), (long long)left, b.shown, p.shown, unit, b.ps,
             p.ps, b.kg, p.kg);
    }

    if (!ownedUnfitted.empty()) {
        buy.push_back(tr("BOUGHT, NOT FITTED - FIT THEM ON THE SETTINGS SCREEN"));
        for (const Candidate &c : ownedUnfitted)
            buy.push_back(std::string("   ") + trf("%s  %+d PS  %+d KG", upper(tuning_part_name(c.part)).c_str(),
                                                 c.dPS, c.dKg));
    }
    buy.push_back(trf("OIL CHANGE  CR. %s  %+d PS", credits(oilPrice).c_str(), oilPS));

    /* the SETTINGS tab: the profile, each adjustable setting now -> as the
     * profile proposes, and what unlocks more */
    std::vector<std::string> settingsTab = settings_tab(base, ctx, b.adjust);
    for (const Candidate &c : cands)
        if (c.unlocks != 0)
            settingsTab.push_back(trf("BUY %s (CR. %s) TO UNLOCK: %s", upper(tuning_part_name(c.part)).c_str(),
                                      credits(c.price).c_str(), adjust_list(c.unlocks).c_str()));
    for (const Candidate &c : ownedUnfitted)
        if (c.unlocks != 0)
            settingsTab.push_back(trf("FIT %s (BOUGHT) TO UNLOCK: %s", upper(tuning_part_name(c.part)).c_str(),
                                      adjust_list(c.unlocks).c_str()));
    g_panel.header = panel_header(ctx, money, b.ps, b.kg, decay);
    for (size_t i = 0; i < g_panel.header.size(); i++)
        TLOG("PC: tuning: panel header #%zu %s", i + 1, g_panel.header[i].c_str());
    for (size_t i = 0; i < buy.size(); i++)
        TLOG("PC: tuning: panel buy[%s] #%zu %s", panelEvent ? (panelValue ? "event,value" : "event")
                                                             : (panelValue ? "value" : "none"),
             i + 1, buy[i].c_str());
    g_panel.buy = buy;
    g_panel.settings = settingsTab;
    tuning_osd::set_filters(panelEvent, panelValue);
    tuning_osd::publish(g_panel.header, g_panel.buy, g_panel.settings);

    const u64 equipAfter = equip_hash(*real);
    const u64 ownedAfter = owned_hash(*real);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    TLOG("PC: tuning: real car after equip=%016llX owned=%016llX %s run=%u event %s rivals-ms=%.3f "
         "ms=%.3f",
         (unsigned long long)equipAfter, (unsigned long long)ownedAfter,
         equipAfter == equipBefore && ownedAfter == ownedBefore ? "same" : "CHANGED", g_runs,
         event ? ctx.event : "none", rivalsMs, ms);
}

/* ---- apply and undo ------------------------------------------------------
 * The panel's keys (platform/tuning_osd.cpp, the window's thread) ask through
 * pc_tuning_advisor_request: one atomic word holds the request's serial and
 * kind, another the monotonic time it was asked at.  The hook takes a new
 * serial on the next GT mode menu frame and does the work there, on the
 * game's thread: only with a car in use that is a garage car
 * (GameStatus::isRunningCarEditable), never for a request older than
 * kRequestMaxAge (no menu frame ran since: a race, a demo).
 *
 * Applying writes each proposal of the SETTINGS tab (the profile of its
 * PROFILE line, AUTO until Left or Right change it),
 * clamped to its range, into the car in use as the Settings screen's sliders
 * do (T082: a damper level sets bound and rebound, the auto gear level the
 * ratios of that level and the final gear it was set with), after a
 * snapshot of its CarSaveEquipments (0x1D0 bytes, plain data); then
 * car_meets_event_regulations (T084), and the snapshot back when it fails.
 * Undoing puts the snapshot back, only on the same car (pointer, serial
 * number, carCode) with the same fitted parts.  The snapshot is in memory
 * only: dropped when the car in use changes or a saved game is loaded (the
 * root page's Load Game, watch_load), gone with the game. */
enum { kRequestApply = 1, kRequestUndo = 2, kRequestProfileNext = 3, kRequestProfilePrevious = 4 };
const unsigned long long kRequestMaxAge = 1000;     /* ms */
std::atomic<unsigned> g_request{0};     /* serial << 2 | kind (the window's thread writes it) */
std::atomic<unsigned long long> g_requestMs{0};
unsigned g_requestTaken;                /* the serial last taken (the game's thread) */

struct Undo {
    bool valid;
    const GarageCar *car;
    int index;
    u64 carCode;
    CarSaveEquipments before;           /* the car before the setup was applied */
    CarSaveEquipments after;            /* and after it (its fitted parts) */
    char lost[0x60];                    /* why it was dropped ("" never applied) */
    const char *lostNotice;             /* and the notice of an undo asked since (N_ marked) */
};
Undo g_undo;

u64 save_hash(const CarSaveEquipments &e)
{
    return fnv1a(&e, sizeof(CarSaveEquipments));
}

bool same_fitted(const CarSaveEquipments &a, const CarSaveEquipments &b)
{
    return memcmp((const u8 *)&a + kPartBegin, (const u8 *)&b + kPartBegin, kPartEnd - kPartBegin) == 0;
}

/* The settings of a car, for the log (stored units; front/rear). */
void values_text(const CarSaveEquipments &e, char *buf, size_t size)
{
    snprintf(buf, size,
             "spring %d/%d height %d/%d bound %d,%d/%d,%d rebound %d,%d/%d,%d camber %d/%d toe %d/%d "
             "stabilizer %d/%d brake %d/%d lsd %d,%d,%d/%d,%d,%d final %d auto-gear %d last-final %d "
             "gears %d,%d,%d,%d,%d,%d,%d,%d downforce %d/%d asm %d tcs %d vcd %d",
             e.frontSpringrate, e.rearSpringrate, e.frontRideheight, e.rearRideheight, e.frontDamperF1B,
             e.frontDamperF2B, e.rearDamperF1B, e.rearDamperF2B, e.frontDamperF1R, e.frontDamperF2R,
             e.rearDamperF1R, e.rearDamperF2R, e.frontCamber, e.rearCamber, e.frontToe, e.rearToe,
             e.frontStabilizer, e.rearStabilizer, e.frontABS, e.rearABS, e.frontLSDparam, e.frontLSDparam2,
             e.frontLSDparam3, e.rearLSDparam, e.rearLSDparam2, e.rearLSDparam3, e.finalGearRatio, e.maxSpeed,
             e.lastFinalGearRatio, e.gearRatio[0], e.gearRatio[1], e.gearRatio[2], e.gearRatio[3],
             e.gearRatio[4], e.gearRatio[5], e.gearRatio[6], e.gearRatio[7], e.clF, e.clR, e.settingASCC,
             e.settingTCSC, e.param4WD);
}

void log_values(const char *stage, const CarSaveEquipments &e)
{
    char values[0x200];
    values_text(e, values, sizeof(values));
    pclog::write("PC: tuning: values %s car %s (%016llX) equip=%016llX %s", stage, g_ctx.carName,
                 (unsigned long long)g_ctx.carCode, (unsigned long long)save_hash(e), values);
}

/* A request turned down: the log's reason, the notice's text (English, N_
 * marked; translated here). */
void refuse(int kind, const char *why, const char *notice)
{
    pclog::write("PC: tuning: refused %s (%s)", kind == kRequestApply ? "apply" : "undo", why);
    settings_menu::notice(tr(notice), 3.0);
}

/* Setting `s' set to v on the car, as the Settings screen's slider does;
 * false for one that is not written (the final gear stays as it is). */
bool write_setting(GarageCar &car, const TuningSetting &s, int v)
{
    CarSaveEquipments &e = car;
    const char *k = s.key;
    if (strcmp(k, "spring-f") == 0)
        e.frontSpringrate = v;
    else if (strcmp(k, "spring-r") == 0)
        e.rearSpringrate = v;
    else if (strcmp(k, "height-f") == 0)
        e.frontRideheight = v;
    else if (strcmp(k, "height-r") == 0)
        e.rearRideheight = v;
    else if (strcmp(k, "damper-f") == 0)     /* one level: bound and rebound */
        e.frontDamperF1B = e.frontDamperF2B = e.frontDamperF1R = e.frontDamperF2R = v;
    else if (strcmp(k, "damper-r") == 0)
        e.rearDamperF1B = e.rearDamperF2B = e.rearDamperF1R = e.rearDamperF2R = v;
    else if (strcmp(k, "bound-f") == 0)
        e.frontDamperF1B = e.frontDamperF2B = v;
    else if (strcmp(k, "bound-r") == 0)
        e.rearDamperF1B = e.rearDamperF2B = v;
    else if (strcmp(k, "rebound-f") == 0)
        e.frontDamperF1R = e.frontDamperF2R = v;
    else if (strcmp(k, "rebound-r") == 0)
        e.rearDamperF1R = e.rearDamperF2R = v;
    else if (strcmp(k, "camber-f") == 0)
        e.frontCamber = v;
    else if (strcmp(k, "camber-r") == 0)
        e.rearCamber = v;
    else if (strcmp(k, "toe-f") == 0)
        e.frontToe = v;
    else if (strcmp(k, "toe-r") == 0)
        e.rearToe = v;
    else if (strcmp(k, "stabilizer-f") == 0)
        e.frontStabilizer = v;
    else if (strcmp(k, "stabilizer-r") == 0)
        e.rearStabilizer = v;
    else if (strcmp(k, "brake-f") == 0)
        e.frontABS = v;
    else if (strcmp(k, "brake-r") == 0)
        e.rearABS = v;
    else if (strcmp(k, "lsd-initial-f") == 0)
        e.frontLSDparam = v;
    else if (strcmp(k, "lsd-initial-r") == 0 || strcmp(k, "ayc") == 0)     /* the AYC level is the rear initial */
        e.rearLSDparam = v;
    else if (strcmp(k, "lsd-accel-f") == 0)
        e.frontLSDparam2 = v;
    else if (strcmp(k, "lsd-accel-r") == 0)
        e.rearLSDparam2 = v;
    else if (strcmp(k, "lsd-decel-f") == 0)
        e.frontLSDparam3 = v;
    else if (strcmp(k, "lsd-decel-r") == 0)
        e.rearLSDparam3 = v;
    else if (strcmp(k, "auto-gear") == 0) {
        /* the level slider (T082 setting_slider_set_gear_auto_level): the
         * level, the ratios of that level (as the gear sliders take them:
         * only a transmission whose ratios have sliders), then the final
         * gear the level was set with */
        e.maxSpeed = v;
        const TransmissionRecord *gear = car.getGearRecord();
        if (gear != nullptr && car.isCVT() == 0 && (tuning_adjust_mask(car) & TUNING_ADJ_GEARS) != 0) {
            static CarSpec spec;        /* 0x3E2 bytes: kept off the stack (the game's thread only) */
            s16 ratios[8];
            car.getSpec(&spec);
            gear_auto_ratios(&spec, v * 10, ratios, 1);
            const int gears = gear->gears < 8 ? gear->gears : 7;
            for (int g = 1; g <= gears; g++)
                e.gearRatio[g] = ratios[g];
        }
        e.lastFinalGearRatio = e.finalGearRatio;
    } else if (strncmp(k, "gear-", 5) == 0 && k[5] >= '1' && k[5] <= '7' && k[6] == '\0')
        e.gearRatio[k[5] - '0'] = v;
    else if (strcmp(k, "downforce-f") == 0)
        e.clF = v;
    else if (strcmp(k, "downforce-r") == 0)
        e.clR = v;
    else if (strcmp(k, "asm") == 0)
        e.settingASCC = v;
    else if (strcmp(k, "tcs") == 0)
        e.settingTCSC = v;
    else if (strcmp(k, "vcd") == 0)
        e.param4WD = v;
    else
        return false;                   /* final-gear */
    return true;
}

/* Whether the car in use may be written now (the log and the notice
 * otherwise). */
bool writable(gt2k_game::GameStatus *gs, GarageCar *car, int kind)
{
    if (car == nullptr) {
        refuse(kind, "no car in use", kind == kRequestApply ? N_("SETUP NOT APPLIED - NO CAR IN USE")
                                                            : N_("CANNOT UNDO - NO CAR IN USE"));
        return false;
    }
    if (gs->isRunningCarEditable() == 0) {
        refuse(kind, "the car in use is not a garage car (isRunningCarEditable 0)",
               kind == kRequestApply ? N_("SETUP NOT APPLIED - THE CAR IN USE IS NOT A GARAGE CAR")
                                     : N_("CANNOT UNDO - THE CAR IN USE IS NOT A GARAGE CAR"));
        return false;
    }
    return true;
}

void apply(gt2k_game::GameStatus *gs, GarageCar *car)
{
    if (!writable(gs, car, kRequestApply))
        return;
    bool found = false;
    const TuningProfile &prof = tuning_profile(pick_label(g_ctx), &found);
    TuningSetting list[64];
    const int n = tuning_settings(*car, prof, list, (int)(sizeof(list) / sizeof(list[0])));
    if (n == 0) {
        refuse(kRequestApply, "nothing to adjust with the fitted parts",
               N_("SETUP NOT APPLIED - NOTHING TO ADJUST WITH THE FITTED PARTS"));
        return;
    }
    CarSaveEquipments &real = *car;
    CarSaveEquipments before;
    memcpy(&before, &real, sizeof(CarSaveEquipments));
    log_values("before-apply", before);
    int written = 0, changed = 0;
    for (int i = 0; i < n; i++) {
        const TuningSetting &s = list[i];
        const int v = s.sug < s.lo ? s.lo : s.sug > s.hi ? s.hi : s.sug;
        if (!write_setting(*car, s, v))
            continue;
        written++;
        changed += v != s.cur ? 1 : 0;
        pclog::write("PC: tuning: applied setting %s %d -> %d (%d .. %d)%s", s.key, s.cur, v, s.lo, s.hi,
                     v != s.cur ? "" : " same");
    }
    if (car_meets_event_regulations(car) == 0) {
        memcpy(&real, &before, sizeof(CarSaveEquipments));
        refuse(kRequestApply, "the event's regulations fail with it; the car's settings restored",
               N_("SETUP NOT APPLIED - IT BREAKS THE EVENT REGULATIONS"));
        log_values("restored", real);
        return;
    }
    g_undo.valid = true;
    g_undo.car = car;
    g_undo.index = car->index;
    g_undo.carCode = car->getCarCode();
    memcpy(&g_undo.before, &before, sizeof(CarSaveEquipments));
    memcpy(&g_undo.after, &real, sizeof(CarSaveEquipments));
    g_undo.lost[0] = '\0';
    pclog::write("PC: tuning: applied car %s (%016llX) profile %s settings %d written %d changed %d "
                 "equip %016llX -> %016llX regulations %s",
                 g_ctx.carName, (unsigned long long)g_ctx.carCode, prof.label, n, written, changed,
                 (unsigned long long)save_hash(before), (unsigned long long)save_hash(real),
                 g_ctx.event[0] == '\0' ? "no event" : "ok");
    log_values("after-apply", real);
    settings_menu::notice(tr("SETUP APPLIED - SAVE THE GAME TO KEEP IT"), 3.0);
}

/* The notices of an undo after the snapshot was dropped */
const char *const kLostCarNotice = N_("CANNOT UNDO - THE CAR IN USE CHANGED");
const char *const kLostLoadNotice = N_("NOTHING TO UNDO");

void undo(gt2k_game::GameStatus *gs, GarageCar *car)
{
    if (!writable(gs, car, kRequestUndo))
        return;
    if (!g_undo.valid) {
        if (g_undo.lost[0] != '\0')
            refuse(kRequestUndo, g_undo.lost, g_undo.lostNotice);
        else
            refuse(kRequestUndo, "nothing applied", N_("NOTHING TO UNDO"));
        return;
    }
    CarSaveEquipments &real = *car;
    if (car != g_undo.car || car->index != g_undo.index || car->getCarCode() != g_undo.carCode) {
        refuse(kRequestUndo, "the car in use changed since the setup was applied",
               N_("CANNOT UNDO - THE CAR IN USE CHANGED"));
        return;
    }
    if (!same_fitted(real, g_undo.after)) {
        refuse(kRequestUndo, "the fitted parts changed since the setup was applied",
               N_("CANNOT UNDO - THE FITTED PARTS CHANGED"));
        return;
    }
    CarSaveEquipments now;
    memcpy(&now, &real, sizeof(CarSaveEquipments));
    log_values("before-undo", now);
    memcpy(&real, &g_undo.before, sizeof(CarSaveEquipments));
    if (car_meets_event_regulations(car) == 0) {
        memcpy(&real, &now, sizeof(CarSaveEquipments));
        refuse(kRequestUndo, "the event's regulations fail with the old settings; the car left as it was",
               N_("CANNOT UNDO - IT BREAKS THE EVENT REGULATIONS"));
        return;
    }
    g_undo.valid = false;
    copy(g_undo.lost, sizeof(g_undo.lost), "");
    pclog::write("PC: tuning: undone car %s (%016llX) equip %016llX -> %016llX", g_ctx.carName,
                 (unsigned long long)g_ctx.carCode, (unsigned long long)save_hash(now),
                 (unsigned long long)save_hash(real));
    log_values("after-undo", real);
    settings_menu::notice(tr("SETUP UNDONE"), 3.0);
}

/* A saved game loaded drops the undo snapshot: the car in use keeps its
 * pointer, serial number and carCode across the load (GameStatus is loaded
 * in place, the cars into the same slots), so take_request's check does not
 * see it, and an undo would write the settings from before the apply over
 * the loaded ones.  The root page's Load Game (action_go_load_game_menu,
 * T037) sets MenuStatus::nextMode to MAIN_MODE_GAME_LOAD and the GT mode
 * menus end; main() runs the memory card's load (T000) and starts them
 * again.  A load done resets MenuStatus (GameStatus::load, T429: nextMode
 * 0), and the new GtmodeControl's root page is entered as
 * ROOT_ENTRY_DEFAULT; nothing loaded (cancelled, a damaged save refused)
 * leaves nextMode at MAIN_MODE_GAME_LOAD for the new session's first frame
 * (begin), then the root page is entered as ROOT_ENTRY_GAME_LOAD
 * (GtmodeControl::mainLoop, T043): the snapshot kept. */
const int kMainModeGameLoad = 26;      /* MAIN_MODE_GAME_LOAD (gtmode_control_internal.h) */
const int kRootEntryGameLoad = 3;      /* ROOT_ENTRY_GAME_LOAD (gtmode_control_internal.h) */
bool g_loadAsked;                      /* a frame saw nextMode MAIN_MODE_GAME_LOAD */

void watch_load(gt2k_game::GameStatus *gs, gt2k_menu::GtmodeControl *ctl)
{
    if (gs->getMenuStatus()->nextMode == kMainModeGameLoad) {
        g_loadAsked = true;
        return;
    }
    if (!g_loadAsked)
        return;
    g_loadAsked = false;
    if (ctl->getMode() == kRootEntryGameLoad) {
        if (g_undo.valid)
            pclog::write("PC: tuning: undo kept (no saved game loaded)");
        return;
    }
    if (!g_undo.valid)
        return;
    g_undo.valid = false;
    copy(g_undo.lost, sizeof(g_undo.lost), "a saved game was loaded since the setup was applied");
    g_undo.lostNotice = kLostLoadNotice;
    pclog::write("PC: tuning: undo dropped (a saved game was loaded)");
}

/* The hook's part: a new request taken and done (or turned down); the undo
 * snapshot dropped when the car in use changed. */
void take_request(gt2k_game::GameStatus *gs, GarageCar *car, const char *page)
{
    if (g_undo.valid && (car != g_undo.car || (car != nullptr && (car->index != g_undo.index ||
                                                                   car->getCarCode() != g_undo.carCode)))) {
        g_undo.valid = false;
        copy(g_undo.lost, sizeof(g_undo.lost), "the car in use changed since the setup was applied");
        g_undo.lostNotice = kLostCarNotice;
        pclog::write("PC: tuning: undo dropped (the car in use changed)");
    }
    const unsigned r = g_request.load(std::memory_order_acquire);
    if (r >> 2 == g_requestTaken)
        return;
    g_requestTaken = r >> 2;
    const int kind = (int)(r & 3u);
    const unsigned long long age = now_ms() - g_requestMs.load(std::memory_order_relaxed);
    pclog::write("PC: tuning: %s requested (serial %u, %llu ms ago) page %s", kind == kRequestApply ? "apply" : "undo",
                 r >> 2, age, page != nullptr && page[0] != '\0' ? page : "-");
    if (age > kRequestMaxAge) {
        refuse(kind, "no GT mode menu frame since the key", kind == kRequestApply
                                                                ? N_("SETUP NOT APPLIED - ONLY IN THE GT MODE MENUS")
                                                                : N_("CANNOT UNDO - ONLY IN THE GT MODE MENUS"));
        return;
    }
    if (kind == kRequestApply)
        apply(gs, car);
    else if (kind == kRequestUndo)
        undo(gs, car);
}

} // namespace

/* The panel's keys (platform/tuning_osd.cpp, the window's thread): 1 apply the SETTINGS tab's proposals, 2 undo; done by the next GT
 * mode menu frame (take_request).  3 and 4 step the PROFILE line to the next
 * or the previous profile (g_pickSteps, taken by the next frame). */
void pc_tuning_advisor_request(int what)
{
    if (what == kRequestProfileNext || what == kRequestProfilePrevious) {
        g_pickSteps.fetch_add(what == kRequestProfileNext ? 1 : -1);
        return;
    }
    g_requestMs.store(now_ms(), std::memory_order_relaxed);
    const unsigned r = g_request.load(std::memory_order_relaxed);
    g_request.store((((r >> 2) + 1) << 2) | ((unsigned)what & 3u), std::memory_order_release);
}

void pc_tuning_advisor_frame(gt2k_menu::GtmodeControl *ctl)
{
    g_heartbeat.store(now_ms(), std::memory_order_relaxed);
    tuning_osd::beat();                 /* the panel: the GT mode menus are up */

    gt2k_game::GameStatus *gs = getGameStatus();
    GarageCar *car = gs->getRunningCar();
    const char *event = gs->getMenuStatus()->event;
    const int index = car != nullptr ? car->index : -1;
    const u64 code = car != nullptr ? car->getCarCode() : 0;
    const int mode = course_mode();
    const bool changed = !g_resolved || car != g_ctx.car || index != g_ctx.carIndex || code != g_ctx.carCode ||
                         strncmp(event, g_ctx.event, sizeof(g_ctx.event)) != 0 || mode != g_ctx.courseMode;
    if (changed) {
        g_logPending = true;
        const auto t0 = std::chrono::steady_clock::now();
        g_ctx.car = car;
        g_ctx.carIndex = index;
        g_ctx.carCode = code;
        if (car != nullptr) {
            snprintf(g_ctx.carName, sizeof(g_ctx.carName), "%s %s", car->getName1(), car->getName2());
            size_t n = strlen(g_ctx.carName);
            while (n > 0 && g_ctx.carName[n - 1] == ' ')
                g_ctx.carName[--n] = '\0';     /* the names are padded */
        } else {
            g_ctx.carName[0] = '\0';
        }
        copy(g_ctx.event, sizeof(g_ctx.event), event);
        g_ctx.courseMode = mode;
        resolve_event(g_ctx);
        g_resolved = true;
        g_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }

    /* the panel's apply / undo, asked since the last frame (the undo
     * snapshot dropped first if a saved game was loaded) */
    watch_load(gs, ctl);
    take_pick_steps(g_ctx);             /* first: an apply asked after it writes the profile shown */
    take_request(gs, car, ctl->getPageManager()->getCurrentPage());

    /* the log, the panel open, or neither: then nothing more */
    g_logOn = settings::debug_tuning_advisor_log();
    if (!g_logOn && !tuning_osd::open())
        return;
    /* no page yet (the frames before a GtmodeControl's first page): the
     * line waits for it */
    const char *page = ctl->getPageManager()->getCurrentPage();
    if (page == nullptr || page[0] == '\0')
        return;
    if (g_logOn && (g_logPending || strncmp(page, g_page, sizeof(g_page)) != 0)) {
        copy(g_page, sizeof(g_page), page);
        log_context(g_ctx, g_page, g_logPending ? g_ms : 0.0);
        g_logPending = false;
    }

    /* the purchase analysis, again when the car, its parts, its oil, the
     * money, the event, the filters or the PROFILE line changed */
    if (car == nullptr) {
        if (!g_noCarShown)
            tuning_osd::publish({tr("NO CAR IN USE")}, {}, {});
        g_noCarShown = true;
        return;
    }
    const bool republish = g_noCarShown;
    g_noCarShown = false;
    AnalysisKey key;
    key.car = car;
    key.index = index;
    key.carCode = code;
    key.equip = equip_hash(*car);
    key.owned = owned_hash(*car);
    key.money = gs->getMoney();
    key.oil = car->getOilMileage();
    copy(key.event, sizeof(key.event), event);
    key.filters = settings::tuning_advisor_filters();
    key.decay = car_decay();
    key.courseMode = g_ctx.courseMode;
    key.laps = settings::lap_forcer() ? settings::forced_laps() : 0;
    key.pick = g_pick;
    if (g_analysed && key.car == g_key.car && key.index == g_key.index && key.carCode == g_key.carCode &&
        key.equip == g_key.equip && key.owned == g_key.owned && key.money == g_key.money && key.oil == g_key.oil &&
        strcmp(key.event, g_key.event) == 0 && key.filters == g_key.filters && key.decay == g_key.decay &&
        key.courseMode == g_key.courseMode && key.laps == g_key.laps && key.pick == g_key.pick) {
        if (republish)
            tuning_osd::publish(g_panel.header, g_panel.buy, g_panel.settings);
        return;
    }
    g_key = key;
    g_analysed = true;
    analyse(car, g_ctx, key.money, key.decay);
}

unsigned long long pc_tuning_advisor_heartbeat_ms()
{
    return g_heartbeat.load(std::memory_order_relaxed);
}

bool pc_tuning_advisor_alive(unsigned ms)
{
    const unsigned long long beat = pc_tuning_advisor_heartbeat_ms();
    return beat != 0 && now_ms() - beat <= ms;
}

#endif /* !_WIN32 */
