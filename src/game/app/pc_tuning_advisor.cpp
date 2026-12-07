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
#include "game/app/pc_tuning_rules.h"
#include "platform/log.h"
#include "platform/settings.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <stdio.h>
#include <string.h>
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
};

Context g_ctx;
bool g_resolved;                        /* g_ctx was resolved once */
char g_page[0x40];                      /* the page of the last log line */
bool g_logPending;                      /* g_ctx changed since the last log line */
double g_ms;                            /* the milliseconds its last resolution took */
unsigned g_runs;                        /* purchase analyses run since the start */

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
    if (ctx.event[0] == '\0')
        pclog::write("PC: tuning: car %s event none profile %s page %s ms=%.3f analyses=%u", car, ctx.profile, page,
                     ms, g_runs);
    else if (!ctx.known)
        pclog::write("PC: tuning: car %s event %s unknown profile %s page %s ms=%.3f analyses=%u", car, ctx.event,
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

/* The optional filters the player chose (BALANCE is always on): both on
 * until the panel's filter row sets them.  The log shows the four states
 * anyway; the key holds the choice so that a change runs it again. */
const unsigned kFilterEvent = 1u, kFilterValue = 2u;
std::atomic<unsigned> g_filters{kFilterEvent | kFilterValue};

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
};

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
        pclog::write("PC: tuning: rival #%d %s %d PS %d kg kg/PS %.2f", i + 1, name, ps, kg, ratio);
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

void analyse(GarageCar *real, const Context &ctx, s64 money)
{
    const auto t0 = std::chrono::steady_clock::now();
    g_runs++;
    const u64 equipBefore = equip_hash(*real);
    const u64 ownedBefore = owned_hash(*real);
    const char *unit = g_002F59D8.powerName();
    const bool event = ctx.event[0] != '\0' && ctx.known;
    const u64 eventCode = event ? nameToCode(ctx.event) : 0;

    GarageCar base;
    base.assign(*real);
    const Eval b = evaluate(base);
    const unsigned regBase = event ? regulation_flags(eventCode, base) : 0;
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
    pclog::write("PC: tuning: analysis car %s (%016llX) %s money %lld power %d %s (%d PS) weight %d kg kg/PS %.2f "
                 "event %s regulation %s candidates %zu wP=%.1f wW=%.3f",
                 ctx.carName, (unsigned long long)ctx.carCode, real->isTurbo() != 0 ? "turbo" : "NA",
                 (long long)money, b.shown, unit, b.ps, b.kg,
                 b.ps > 0 ? (double)b.kg / b.ps : 0.0, event ? ctx.event : "none",
                 event ? (regBase == 0 ? "ok" : regText) : "-", cands.size(), wP, wW);
    pclog::write("PC: tuning: real car before equip=%016llX owned=%016llX", (unsigned long long)equipBefore,
                 (unsigned long long)ownedBefore);

    /* the event's rivals (EVENT filter) */
    double rivalsMs = 0.0;
    if (event) {
        const auto r0 = std::chrono::steady_clock::now();
        const Rivals rv = rivals_of(eventCode);
        rivalsMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - r0).count();
        const double mine = b.ps > 0 ? (double)b.kg / b.ps : 0.0;
        if (rv.count == 0)
            pclog::write("PC: tuning: rivals: none (event %s) player %.2f kg/PS", ctx.event, mine);
        else
            pclog::write("PC: tuning: rivals: best %.2f median %.2f deficit %d PS player %.2f kg/PS "
                         "median-deficit %d PS n=%d best-car %s (%d PS %d kg) estimate ms=%.3f",
                         rv.best, rv.median, deficit_ps(b.kg, b.ps, rv.best), mine,
                         deficit_ps(b.kg, b.ps, rv.median), rv.count, rv.bestName, rv.bestPS, rv.bestKg, rivalsMs);
    }

    char unlocks[0x100];
    for (const Candidate &c : cands) {
        tuning_adjust_text(c.unlocks, unlocks, sizeof(unlocks));
        regulation_text(c.regNew, regText, sizeof(regText));
        pclog::write("PC: tuning: cand %s (0x%02X) price=%d dPS=%+d dKg=%+d power %d->%d %s unlocks: %s reg=%s "
                     "tier=%s score=%.3f%s%s",
                     tuning_part_name(c.part), c.part, c.price, c.dPS, c.dKg, b.shown, c.after.shown, unit, unlocks,
                     !event ? "-" : (c.regNew == 0 ? "ok" : regText), tier_name(c.prio.tier), c.score,
                     c.price > money ? " over-balance" : "", c.prio.controlWarning ? " warn:control" : "");
    }
    for (const Candidate &c : ownedUnfitted) {
        tuning_adjust_text(c.unlocks, unlocks, sizeof(unlocks));
        pclog::write("PC: tuning: owned-not-fitted %s (0x%02X) dPS=%+d dKg=%+d after=%d %s unlocks: %s "
                     "(fit it on the Settings screen)",
                     tuning_part_name(c.part), c.part, c.dPS, c.dKg, c.after.shown, unit, unlocks);
    }
    if (hasRequired)
        pclog::write("PC: tuning: required %s (0x%02X) price=%d (the event needs them)%s",
                     tuning_part_name(required.part), required.part, required.price,
                     required.price > money ? " over-balance" : "");

    /* the oil change: its service price, the power of fresh oil */
    {
        GarageCar copy;
        copy.assign(*real);
        copy.changeOil();
        const Eval o = evaluate(copy);
        pclog::write("PC: tuning: oil-change price=%d dPS=%+d after=%d %s oil-dirt=%.3f",
                     product_config()->servicePrice("oil_change"), o.ps - b.ps, o.shown, unit,
                     (double)real->getOilDirt());
    }

    for (const FilterState &fs : kFilterStates) {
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
            const int bonus = fs.value ? (TUNING_TIER_POWER - c.prio.tier) * 100 - c.prio.rank : 0;
            tuning_adjust_text(c.unlocks, unlocks, sizeof(unlocks));
            pclog::write("PC: tuning: buy[%s] #%zu %s (0x%02X) price=%d dPS=%+d dKg=%+d unlocks: %s score=%.3f "
                         "bonus=%d %s left=%lld%s",
                         fs.name, i + 1, tuning_part_name(c.part), c.part, c.price, c.dPS, c.dKg, unlocks, c.score,
                         bonus, why, (long long)left, c.prio.controlWarning ? " warn:control" : "");
            if (on < sizeof(order))
                on += snprintf(order + on, sizeof(order) - on, "%s%02X", on > 0 ? "," : "", c.part);
        }
        const Eval p = evaluate(plan);
        pclog::write("PC: tuning: order filters=%s n=%zu: %s", fs.name, list.size(), order[0] ? order : "-");
        pclog::write("PC: tuning: plan filters=%s parts=%d cost=%lld left=%lld power %d->%d %s (%d->%d PS) "
                     "weight %d->%d kg",
                     fs.name, picks, (long long)(money - left), (long long)left, b.shown, p.shown, unit, b.ps,
                     p.ps, b.kg, p.kg);
    }

    const u64 equipAfter = equip_hash(*real);
    const u64 ownedAfter = owned_hash(*real);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    pclog::write("PC: tuning: real car after equip=%016llX owned=%016llX %s run=%u event %s rivals-ms=%.3f "
                 "ms=%.3f",
                 (unsigned long long)equipAfter, (unsigned long long)ownedAfter,
                 equipAfter == equipBefore && ownedAfter == ownedBefore ? "same" : "CHANGED", g_runs,
                 event ? ctx.event : "none", rivalsMs, ms);
}

} // namespace

void pc_tuning_advisor_frame(gt2k_menu::GtmodeControl *ctl)
{
    g_heartbeat.store(now_ms(), std::memory_order_relaxed);

    gt2k_game::GameStatus *gs = getGameStatus();
    GarageCar *car = gs->getRunningCar();
    const char *event = gs->getMenuStatus()->event;
    const int index = car != nullptr ? car->index : -1;
    const u64 code = car != nullptr ? car->getCarCode() : 0;
    const bool changed = !g_resolved || car != g_ctx.car || index != g_ctx.carIndex || code != g_ctx.carCode ||
                         strncmp(event, g_ctx.event, sizeof(g_ctx.event)) != 0;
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
        resolve_event(g_ctx);
        g_resolved = true;
        g_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }

    if (!settings::debug_tuning_advisor_log())
        return;
    /* no page yet (the frames before a GtmodeControl's first page): the
     * line waits for it */
    const char *page = ctl->getPageManager()->getCurrentPage();
    if (page == nullptr || page[0] == '\0')
        return;
    if (g_logPending || strncmp(page, g_page, sizeof(g_page)) != 0) {
        copy(g_page, sizeof(g_page), page);
        log_context(g_ctx, g_page, g_logPending ? g_ms : 0.0);
        g_logPending = false;
    }

    /* the purchase analysis, again when the car, its parts, its oil, the
     * money, the event or the filters changed */
    if (car == nullptr)
        return;
    AnalysisKey key;
    key.car = car;
    key.index = index;
    key.carCode = code;
    key.equip = equip_hash(*car);
    key.owned = owned_hash(*car);
    key.money = gs->getMoney();
    key.oil = car->getOilMileage();
    copy(key.event, sizeof(key.event), event);
    key.filters = g_filters.load(std::memory_order_relaxed);
    if (g_analysed && key.car == g_key.car && key.index == g_key.index && key.carCode == g_key.carCode &&
        key.equip == g_key.equip && key.owned == g_key.owned && key.money == g_key.money && key.oil == g_key.oil &&
        strcmp(key.event, g_key.event) == 0 && key.filters == g_key.filters)
        return;
    g_key = key;
    g_analysed = true;
    analyse(car, g_ctx, key.money);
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
