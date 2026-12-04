/* pc_tuning_advisor.cpp - the tuning advisor's game-thread side
 * (pc_tuning_advisor.h).  No original: new PC code, Linux only. */
#ifndef _WIN32
#include "game/app/pc_tuning_advisor.h"
#include "game/save/T429_game_status.h"          /* getGameStatus, GameStatus (menu), MenuStatus, GarageCar */
#include "game/menu/gtmode/T043_gtmode_control.h"       /* GtmodeControl (pm: the current page) */
#include "game/data/T481_car_data_base.h"        /* g_002EBD88, nameToCode */
#include "game/data/T484_race_database.h"        /* RaceEvent, CourseRecord, COURSE_KIND_DIRT */
#include "platform/log.h"
#include "platform/settings.h"

#include <atomic>
#include <chrono>
#include <stdio.h>
#include <string.h>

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
        pclog::write("PC: tuning: car %s event none profile %s page %s ms=%.3f", car, ctx.profile, page, ms);
    else if (!ctx.known)
        pclog::write("PC: tuning: car %s event %s unknown profile %s page %s ms=%.3f", car, ctx.event,
                     ctx.profile, page, ms);
    else
        pclog::write("PC: tuning: car %s event %s course %s kind %d reverse %d profile %s (\"%s\") page %s "
                     "ms=%.3f",
                     car, ctx.event, ctx.course, ctx.kind, ctx.reverse ? 1 : 0, ctx.profile, ctx.courseName,
                     page, ms);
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
