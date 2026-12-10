/* pc_tuning_rules.cpp - the tuning advisor's own tables (pc_tuning_rules.h).
 * No original: new PC code, Linux only. */
#ifndef _WIN32
#include "game/app/pc_tuning_rules.h"
#include "game/data/T482_car_equipments.h"       /* CarEquipments, the part ids, the part records, CarSpec */
#include "game/car/physics/T294_gear_auto.h"     /* gear_auto_ratios, gear_auto_ranges */
#include "platform/ui_text.h"                    /* N_ (the panel's labels) */

#include <stdio.h>
#include <string.h>

namespace {

const char *const kPartNames[] = {
    "Normal Brakes",                    /* 0x00 */
    "Racing Brakes",
    "No Brake Controller",
    "Brake Balance Controller",
    "Normal Clutch",                    /* 0x04 */
    "Single Plate Clutch",
    "Twin Plate Clutch",
    "Triple Plate Clutch",
    "Normal Computer",                  /* 0x08 */
    "Racing Chip",
    "No Displacement Up",
    "Displacement Up",
    "Displacement Up (done)",           /* 0x0C */
    "No Engine Balancing",
    "Engine Balancing",
    "Normal Flywheel",
    "Sports Flywheel",                  /* 0x10 */
    "Semi-Racing Flywheel",
    "Racing Flywheel",
    "Normal Transmission",
    "Close Transmission",               /* 0x14 */
    "Super Close Transmission",
    "Fully Customizable Transmission",
    "Normal Intercooler",
    "Sports Intercooler",               /* 0x18 */
    "Racing Intercooler",
    "No Weight Reduction",
    "Weight Reduction Stage 1",
    "Weight Reduction Stage 2",         /* 0x1C */
    "Weight Reduction Stage 3",
    "Normal LSD",
    "1-Way LSD",
    "2-Way LSD",                        /* 0x20 */
    "1.5-Way LSD",
    "Fully Customizable LSD",
    "AYC Controller",
    "Normal Muffler",                   /* 0x24 */
    "Sports Muffler",
    "Semi-Racing Muffler",
    "Racing Muffler",
    "No NA Tune",                       /* 0x28 */
    "NA Tune Stage 1",
    "NA Tune Stage 2",
    "NA Tune Stage 3",
    "No Port Polish",                   /* 0x2C */
    "Port Polish",
    "Normal Propeller Shaft",
    "Carbon Propeller Shaft",
    "No Racing Modification",           /* 0x30 */
    "Racing Modification",
    "Normal Suspension",
    "Sports Suspension",
    "Semi-Racing Suspension",           /* 0x34 */
    "Fully Customizable Suspension",
    "No TCS Controller",
    "TCS Controller",
    "Normal Tires (F)",                 /* 0x38 */
    "Sports Tires (F)",
    "Racing Super Hard Tires (F)",
    "Racing Hard Tires (F)",
    "Racing Medium Hard Tires (F)",     /* 0x3C */
    "Racing Medium Tires (F)",
    "Racing Medium Soft Tires (F)",
    "Racing Soft Tires (F)",
    "Racing Super Soft Tires (F)",      /* 0x40 */
    "Control Tires (F)",
    "Dirt Tires (F)",
    "Normal Tires (R)",
    "Sports Tires (R)",                 /* 0x44 */
    "Racing Super Hard Tires (R)",
    "Racing Hard Tires (R)",
    "Racing Medium Hard Tires (R)",
    "Racing Medium Tires (R)",          /* 0x48 */
    "Racing Medium Soft Tires (R)",
    "Racing Soft Tires (R)",
    "Racing Super Soft Tires (R)",
    "Control Tires (R)",                /* 0x4C */
    "Dirt Tires (R)",
    "No Turbo Kit",
    "Turbo Stage 1",
    "Turbo Stage 2",                    /* 0x50 */
    "Turbo Stage 3",
    "Turbo Stage 4",
    "No ASM",
    "ASM Controller",                   /* 0x54 */
    "Normal Drivetrain",
    "VCD"
};
static_assert(sizeof(kPartNames) / sizeof(kPartNames[0]) == PART_COUNT, "a name per part id");

const char *const kAdjustNames[TUNING_ADJ_COUNT] = {
    "spring", "height", "damper", "bound-rebound", "camber", "toe", "stabilizer", "brake-balance",
    "lsd-initial", "lsd-accel", "lsd-decel", "final-gear", "auto-gear", "gear-ratios", "downforce",
    "ayc", "asm", "tcs", "vcd"
};
static_assert(sizeof(kAdjustNames) / sizeof(kAdjustNames[0]) == TUNING_ADJ_COUNT, "a name per setting");

/* The value tier, in the guides' order. */
const int kValueOrder[] = {
    PART_COMPUTER_ROM,
    PART_LIGHTWEIGHT_STAGE1,
    PART_LIGHTWEIGHT_STAGE2,
    PART_MUFFLER_RACING,
    PART_PORT_POLISH,
    PART_FLYWHEEL_RACING,
    PART_CLUTCH_TRIPLE,
    PART_PROPELLER_SHAFT_CARBON,
    PART_INTERCOOLER_RACING
};

/* The parts that unlock settings. */
const int kUnlockOrder[] = {
    PART_SUSPENSION_FULL_CUSTOM,
    PART_GEAR_FULL_CUSTOM,
    PART_LSD_FULL_CUSTOM,
    PART_BRAKE_CONTROLLER,
    PART_DRIVETRAIN_VCD,
    PART_LSD_AYC
};

/* The expensive power, last. */
const int kPowerOrder[] = {
    PART_NA_TUNE_STAGE2,
    PART_TURBINE_STAGE2,
    PART_NA_TUNE_STAGE3,
    PART_TURBINE_STAGE3,
    PART_TURBINE_STAGE4
};

int rank_in(const int *list, int count, int part)
{
    for (int i = 0; i < count; i++)
        if (list[i] == part)
            return i;
    return -1;
}

} // namespace

const char *tuning_part_name(int part)
{
    if (part < 0 || part >= PART_COUNT)
        return "?";
    return kPartNames[part];
}

/* T084's can_adjust_* (0x00168A40 .. 0x001691A0) on `car', each record
 * checked for NULL (no part of the category: nothing to adjust). */
unsigned tuning_adjust_mask(CarEquipments &car)
{
    unsigned mask = 0;
    const SuspensionRecord *sus = car.getSuspensionRecord();
    if (sus != nullptr) {
        if (sus->springRateFMin != sus->springRateFMax || sus->springRateRMin != sus->springRateRMax)
            mask |= TUNING_ADJ_SPRING;
        if (sus->heightFMin != sus->heightFMax || sus->heightRMin != sus->heightRMax)
            mask |= TUNING_ADJ_HEIGHT;
        if (sus->camberFMin != sus->camberFMax || sus->camberRMin != sus->camberRMax)
            mask |= TUNING_ADJ_CAMBER;
        if (sus->toeFMin != sus->toeFMax || sus->toeRMin != sus->toeRMax)
            mask |= TUNING_ADJ_TOE;
        if (sus->stabilizerFCount != 1 || sus->stabilizerRCount != 1)
            mask |= TUNING_ADJ_STABILIZER;
    }
    const int suspension = car.getSuspensionPart();
    if (suspension != PART_NONE && suspension != PART_SUSPENSION && suspension != PART_SUSPENSION_FULL_CUSTOM)
        mask |= TUNING_ADJ_DAMPER;
    if (suspension == PART_SUSPENSION_FULL_CUSTOM)
        mask |= TUNING_ADJ_BOUND;
    const BrakeControllerRecord *brc = car.getBrakecontrollerRecord();
    if (brc != nullptr && (brc->countF != 1 || brc->countR != 1))
        mask |= TUNING_ADJ_BRAKE;
    const LsdRecord *lsd = car.getLSDRecord();
    if (lsd != nullptr) {
        if (lsd->initialFMin != lsd->initialFMax || lsd->initialRMin != lsd->initialRMax)
            mask |= TUNING_ADJ_LSD_INITIAL;
        if (lsd->accelFMin != lsd->accelFMax || lsd->accelRMin != lsd->accelRMax)
            mask |= TUNING_ADJ_LSD_ACCEL;
        if (lsd->decelFMin != lsd->decelFMax || lsd->decelRMin != lsd->decelRMax)
            mask |= TUNING_ADJ_LSD_DECEL;
    }
    const TransmissionRecord *gear = car.getGearRecord();
    if (gear != nullptr) {
        if (gear->finalGearRatioMin != gear->finalGearRatioMax)
            mask |= TUNING_ADJ_FINAL;
        if (gear->maxSpeedMin != gear->maxSpeedMax)
            mask |= TUNING_ADJ_AUTO_GEAR;
    }
    if (car.getGearPart() == PART_GEAR_FULL_CUSTOM)
        mask |= TUNING_ADJ_GEARS;
    const RacingModifyRecord *rm = car.getRacingmodifyRecord();
    if (rm != nullptr && (rm->aeroFMin != rm->aeroFMax || rm->aeroRMin != rm->aeroRMax))
        mask |= TUNING_ADJ_AERO;
    if (car.getLSDPart() == PART_LSD_AYC)
        mask |= TUNING_ADJ_AYC;
    const AsccRecord *asc = car.getASCCRecord();
    if (asc != nullptr && asc->count0 != 1)
        mask |= TUNING_ADJ_ASM;
    const TcsRecord *tcs = car.getTCSCRecord();
    if (tcs != nullptr && tcs->count != 1)
        mask |= TUNING_ADJ_TCS;
    const DrivetrainRecord *dt = car.getDrivetrainRecord();
    if (dt != nullptr && dt->vcdMin != dt->vcdMax)
        mask |= TUNING_ADJ_VCD;
    return mask;
}

const char *tuning_adjust_name(int i)
{
    if (i < 0 || i >= TUNING_ADJ_COUNT)
        return "?";
    return kAdjustNames[i];
}

void tuning_adjust_text(unsigned mask, char *buf, int size)
{
    if (size <= 0)
        return;
    buf[0] = '\0';
    int n = 0;
    for (int i = 0; i < TUNING_ADJ_COUNT && n < size; i++) {
        if ((mask & (1u << i)) == 0)
            continue;
        n += snprintf(buf + n, size - n, "%s%s", n > 0 ? "," : "", kAdjustNames[i]);
    }
    if (buf[0] == '\0')
        snprintf(buf, size, "-");
}

TuningPriority tuning_priority(int part)
{
    TuningPriority p{TUNING_TIER_OTHER, 0, false};
    int r;
    if ((r = rank_in(kValueOrder, (int)(sizeof(kValueOrder) / sizeof(kValueOrder[0])), part)) >= 0)
        p = {TUNING_TIER_VALUE, r, false};
    else if ((r = rank_in(kUnlockOrder, (int)(sizeof(kUnlockOrder) / sizeof(kUnlockOrder[0])), part)) >= 0)
        p = {TUNING_TIER_UNLOCK, r, false};
    else if ((r = rank_in(kPowerOrder, (int)(sizeof(kPowerOrder) / sizeof(kPowerOrder[0])), part)) >= 0)
        p = {TUNING_TIER_POWER, r, false};
    p.controlWarning = part == PART_NA_TUNE_STAGE3 || part == PART_TURBINE_STAGE4;
    return p;
}

bool tuning_is_tire(int part)
{
    return part >= PART_FRONT_TIRE && part <= PART_REAR_TIRE_DIRT;
}

/* ---- the setting proposals ---------------------------------------------- */

namespace {

/* Our own reading of each course (no guide's text): what it asks of the
 * car, as steps of 1 .. 5.
 *   label         spring  height  damper  stabil. brake   downf.  gear camber dirt  notLongest */
const TuningProfile kProfiles[] = {
    /* no event, or a course without a row: the middle of every range */
    {"GENERAL",     {3, 3}, {3, 3}, {3, 3}, {3, 3}, {3, 3}, {3, 3}, 3, 3, false, false},
    /* loose surface: soft and high, short gears, even drive */
    {"DIRT",        {1, 1}, {5, 5}, {2, 2}, {1, 1}, {3, 2}, {4, 5}, 2, 1, true, false},
    /* long straights and fast banking: stiff and low, little wing, long
     * gears but never the longest */
    {"testcourse",  {4, 4}, {2, 2}, {4, 4}, {4, 4}, {3, 2}, {1, 2}, 4, 1, false, true},
    /* the oval: the stiffest, lowest and longest */
    {"super",       {5, 5}, {1, 1}, {4, 4}, {5, 5}, {2, 2}, {1, 1}, 5, 1, false, false},
    /* tight, bumpy streets: supple rear, most wing, shortest gears */
    {"montecarlo",  {3, 2}, {3, 3}, {3, 3}, {3, 2}, {4, 3}, {5, 5}, 1, 5, false, false},
    /* mountain circuit, climbs and fast sweepers */
    {"trialmt",     {3, 3}, {3, 3}, {3, 3}, {3, 3}, {3, 3}, {4, 4}, 3, 4, false, false},
    {"deepforest",  {3, 3}, {3, 3}, {3, 3}, {4, 3}, {3, 3}, {3, 4}, 3, 3, false, false},
    /* fast, a long straight */
    {"grandvalley", {4, 4}, {2, 2}, {4, 4}, {4, 4}, {3, 3}, {2, 3}, 4, 3, false, false},
    {"laguna",      {3, 3}, {3, 3}, {3, 3}, {3, 3}, {3, 3}, {4, 4}, 3, 4, false, false},
    {"midfield",    {4, 3}, {2, 2}, {4, 3}, {4, 3}, {3, 3}, {3, 3}, 3, 3, false, false},
    /* city circuits: kerbs and slow corners */
    {"rome",        {3, 3}, {2, 2}, {3, 3}, {3, 3}, {4, 3}, {4, 4}, 2, 4, false, false},
    {"seattle",     {3, 3}, {3, 3}, {3, 3}, {3, 3}, {4, 3}, {4, 4}, 3, 4, false, false},
    {"akasaka",     {4, 3}, {2, 2}, {3, 3}, {3, 3}, {4, 3}, {3, 3}, 3, 4, false, false},
    {"route11",     {4, 4}, {2, 2}, {4, 4}, {4, 4}, {3, 3}, {2, 3}, 4, 3, false, false},
    {"route5_dry",  {3, 3}, {2, 2}, {3, 3}, {3, 3}, {3, 3}, {3, 3}, 3, 3, false, false},
    /* the wet Route 5: soft, more wing, shorter gears */
    {"route5",      {2, 2}, {3, 3}, {2, 2}, {2, 2}, {3, 2}, {5, 5}, 2, 2, false, false},
    {"apricot",     {3, 3}, {2, 2}, {3, 3}, {3, 3}, {4, 3}, {4, 4}, 2, 4, false, false},
    {"slalom80r",   {3, 3}, {2, 2}, {3, 3}, {3, 3}, {4, 3}, {5, 5}, 2, 5, false, false},
    {"tahitiroad",  {3, 3}, {3, 3}, {3, 3}, {3, 3}, {3, 3}, {3, 3}, 3, 3, false, false},
};

/* Shared steps: LSD initial / acceleration / deceleration, AYC, ASM, TCS
 * (the level the screen shows), VCD (towards the rear: few to the front;
 * even on dirt). */
struct Shared {
    int lsdInitial, lsdAccel, lsdDecel, ayc, asm_, tcs, vcd;
};
const Shared kTarmac = {2, 3, 2, 3, 2, 2, kTuningVcdIsFrontShare ? 2 : 4};
const Shared kDirt = {2, 4, 2, 4, 3, 3, kTuningVcdIsFrontShare ? 5 : 1};

const int kToeZero = 0x80;              /* u033's TOE_ZERO: no toe */
const int kCamberFront[2] = {30, 45};   /* tenths of a degree, steps 1 and 5 */
const int kCamberRear = 25;

int clampi(int v, int lo, int hi)
{
    if (lo > hi) {
        const int t = lo;
        lo = hi;
        hi = t;
    }
    return v < lo ? lo : v > hi ? hi : v;
}

/* The list being filled: a side is left out when the setting is locked or
 * its range is a single value. */
struct Out {
    TuningSetting *out;
    int max, n;
    unsigned mask;
    void add(int bit, const char *key, const char *label, int cur, int sug, int lo, int hi, int unit, int aux = 0)
    {
        if ((mask & (1u << bit)) == 0 || lo >= hi || n >= max)
            return;                     /* locked, or a single value (a level count of 1) */
        out[n++] = {bit, key, label, cur, clampi(sug, lo, hi), lo, hi, unit, aux};
    }
};

const char *const kGearKeys[8] = {"gear-r", "gear-1", "gear-2", "gear-3", "gear-4", "gear-5", "gear-6", "gear-7"};
const char *const kGearLabels[8] = {N_("GEAR R"), N_("GEAR 1"), N_("GEAR 2"), N_("GEAR 3"),
                                    N_("GEAR 4"), N_("GEAR 5"), N_("GEAR 6"), N_("GEAR 7")};

} // namespace

const TuningProfile &tuning_profile(const char *label, bool *found)
{
    for (const TuningProfile &p : kProfiles) {
        if (label != nullptr && strcmp(p.label, label) == 0) {
            if (found != nullptr)
                *found = true;
            return p;
        }
    }
    if (found != nullptr)
        *found = false;
    return kProfiles[0];
}

int tuning_scale(int q, int lo, int hi)
{
    q = clampi(q, 1, 5);
    /* round((q - 1) x (hi - lo) / 4), halves away from zero, in integers
     * (the game thread's FPU rounds toward zero) */
    const int num = (q - 1) * (hi - lo);
    const int step = num >= 0 ? (2 * num + 4) / 8 : -((-2 * num + 4) / 8);
    return clampi(lo + step, lo, hi);
}

int tuning_settings(CarEquipments &car, const TuningProfile &p, TuningSetting *out, int max)
{
    Out o{out, max, 0, tuning_adjust_mask(car)};
    const Shared &sh = p.dirt ? kDirt : kTarmac;

    const SuspensionRecord *sus = car.getSuspensionRecord();
    if (sus != nullptr) {
        o.add(0, "spring-f", N_("SPRING RATE F"), car.frontSpringrate,
              tuning_scale(p.spring[0], sus->springRateFMin, sus->springRateFMax), sus->springRateFMin,
              sus->springRateFMax, TUNING_UNIT_TENTH);
        o.add(0, "spring-r", N_("SPRING RATE R"), car.rearSpringrate,
              tuning_scale(p.spring[1], sus->springRateRMin, sus->springRateRMax), sus->springRateRMin,
              sus->springRateRMax, TUNING_UNIT_TENTH);
        o.add(1, "height-f", N_("RIDE HEIGHT F"), car.frontRideheight,
              tuning_scale(p.height[0], sus->heightFMin, sus->heightFMax), sus->heightFMin, sus->heightFMax,
              TUNING_UNIT_PLAIN);
        o.add(1, "height-r", N_("RIDE HEIGHT R"), car.rearRideheight,
              tuning_scale(p.height[1], sus->heightRMin, sus->heightRMax), sus->heightRMin, sus->heightRMax,
              TUNING_UNIT_PLAIN);
        /* sports / semi-racing: one damper level per axle */
        o.add(2, "damper-f", N_("DAMPER F"), car.frontDamperF1B, tuning_scale(p.damper[0], 1, sus->damperFCount), 1,
              sus->damperFCount, TUNING_UNIT_PLAIN);
        o.add(2, "damper-r", N_("DAMPER R"), car.rearDamperF1B, tuning_scale(p.damper[1], 1, sus->damperRCount), 1,
              sus->damperRCount, TUNING_UNIT_PLAIN);
        /* fully customizable: the bound from the lower half of its range,
         * the rebound twice it */
        const int boundF = tuning_scale(p.damper[0], 1, 1 + (sus->damperFCount - 1) / 2);
        const int boundR = tuning_scale(p.damper[1], 1, 1 + (sus->damperRCount - 1) / 2);
        o.add(3, "bound-f", N_("BOUND F"), car.frontDamperF1B, boundF, 1, sus->damperFCount, TUNING_UNIT_PLAIN);
        o.add(3, "bound-r", N_("BOUND R"), car.rearDamperF1B, boundR, 1, sus->damperRCount, TUNING_UNIT_PLAIN);
        o.add(3, "rebound-f", N_("REBOUND F"), car.frontDamperF1R, 2 * boundF, 1, sus->reboundFCount,
              TUNING_UNIT_PLAIN);
        o.add(3, "rebound-r", N_("REBOUND R"), car.rearDamperF1R, 2 * boundR, 1, sus->reboundRCount,
              TUNING_UNIT_PLAIN);
        o.add(4, "camber-f", N_("CAMBER F"), car.frontCamber,
              tuning_scale(p.camber, kCamberFront[0], kCamberFront[1]), sus->camberFMin, sus->camberFMax,
              TUNING_UNIT_TENTH);
        o.add(4, "camber-r", N_("CAMBER R"), car.rearCamber, kCamberRear, sus->camberRMin, sus->camberRMax,
              TUNING_UNIT_TENTH);
        o.add(5, "toe-f", N_("TOE F"), car.frontToe, kToeZero, sus->toeFMin, sus->toeFMax, TUNING_UNIT_TOE);
        o.add(5, "toe-r", N_("TOE R"), car.rearToe, kToeZero, sus->toeRMin, sus->toeRMax, TUNING_UNIT_TOE);
        o.add(6, "stabilizer-f", N_("STABILIZER F"), car.frontStabilizer,
              tuning_scale(p.stabilizer[0], 1, sus->stabilizerFCount), 1, sus->stabilizerFCount, TUNING_UNIT_PLAIN);
        o.add(6, "stabilizer-r", N_("STABILIZER R"), car.rearStabilizer,
              tuning_scale(p.stabilizer[1], 1, sus->stabilizerRCount), 1, sus->stabilizerRCount, TUNING_UNIT_PLAIN);
    }
    const BrakeControllerRecord *brc = car.getBrakecontrollerRecord();
    if (brc != nullptr) {
        o.add(7, "brake-f", N_("BRAKE BALANCE F"), car.frontABS, tuning_scale(p.brake[0], 1, brc->countF), 1,
              brc->countF, TUNING_UNIT_PLAIN);
        o.add(7, "brake-r", N_("BRAKE BALANCE R"), car.rearABS, tuning_scale(p.brake[1], 1, brc->countR), 1,
              brc->countR, TUNING_UNIT_PLAIN);
    }
    const LsdRecord *lsd = car.getLSDRecord();
    const bool ayc = car.getLSDPart() == PART_LSD_AYC;
    if (lsd != nullptr) {
        o.add(8, "lsd-initial-f", N_("LSD INITIAL F"), car.frontLSDparam,
              tuning_scale(sh.lsdInitial, lsd->initialFMin, lsd->initialFMax), lsd->initialFMin, lsd->initialFMax,
              TUNING_UNIT_PLAIN);
        if (!ayc)                       /* with the AYC the rear initial is the AYC level */
            o.add(8, "lsd-initial-r", N_("LSD INITIAL R"), car.rearLSDparam,
                  tuning_scale(sh.lsdInitial, lsd->initialRMin, lsd->initialRMax), lsd->initialRMin,
                  lsd->initialRMax, TUNING_UNIT_PLAIN);
        o.add(9, "lsd-accel-f", N_("LSD ACCEL F"), car.frontLSDparam2,
              tuning_scale(sh.lsdAccel, lsd->accelFMin, lsd->accelFMax), lsd->accelFMin, lsd->accelFMax,
              TUNING_UNIT_PLAIN);
        o.add(9, "lsd-accel-r", N_("LSD ACCEL R"), car.rearLSDparam2,
              tuning_scale(sh.lsdAccel, lsd->accelRMin, lsd->accelRMax), lsd->accelRMin, lsd->accelRMax,
              TUNING_UNIT_PLAIN);
        o.add(10, "lsd-decel-f", N_("LSD DECEL F"), car.frontLSDparam3,
              tuning_scale(sh.lsdDecel, lsd->decelFMin, lsd->decelFMax), lsd->decelFMin, lsd->decelFMax,
              TUNING_UNIT_PLAIN);
        o.add(10, "lsd-decel-r", N_("LSD DECEL R"), car.rearLSDparam3,
              tuning_scale(sh.lsdDecel, lsd->decelRMin, lsd->decelRMax), lsd->decelRMin, lsd->decelRMax,
              TUNING_UNIT_PLAIN);
        o.add(15, "ayc", N_("AYC"), car.rearLSDparam, tuning_scale(sh.ayc, lsd->initialRMin, lsd->initialRMax),
              lsd->initialRMin, lsd->initialRMax, TUNING_UNIT_PLAIN);
    }
    const TransmissionRecord *gear = car.getGearRecord();
    if (gear != nullptr) {
        /* the final gear stays as it is */
        o.add(11, "final-gear", N_("FINAL GEAR"), car.finalGearRatio, car.finalGearRatio, gear->finalGearRatioMin,
              gear->finalGearRatioMax, TUNING_UNIT_THOUSANDTH);
        int level = tuning_scale(p.gear, gear->maxSpeedMin, gear->maxSpeedMax);
        if (p.notLongestGear && level >= gear->maxSpeedMax && gear->maxSpeedMax > gear->maxSpeedMin)
            level = gear->maxSpeedMax - 1;
        o.add(12, "auto-gear", N_("AUTO GEAR LEVEL"), car.maxSpeed, level, gear->maxSpeedMin, gear->maxSpeedMax,
              TUNING_UNIT_PLAIN);
        /* the ratios of that level and their ranges, as the level slider
         * sets them (T082 setting_gear_apply_auto_level): the ratios for
         * the level, the ranges for the level and the final gear the last
         * level was set with */
        if ((o.mask & TUNING_ADJ_GEARS) != 0 && car.isCVT() == 0) {
            if ((o.mask & TUNING_ADJ_AUTO_GEAR) == 0)
                level = car.maxSpeed;
            static CarSpec spec;        /* 0x3E2 bytes: kept off the stack (the game thread only) */
            s16 ratios[8], lo[8], hi[8];
            car.getSpec(&spec);
            gear_auto_ratios(&spec, level * 10, ratios, 1);
            car.getSpec(&spec);
            gear_auto_ranges(&spec, level * 10, (s16)car.lastFinalGearRatio, lo, hi);
            const int gears = gear->gears < 8 ? gear->gears : 7;
            for (int g = 1; g <= gears; g++)
                o.add(13, kGearKeys[g], kGearLabels[g], car.gearRatio[g], ratios[g], lo[g], hi[g],
                      TUNING_UNIT_THOUSANDTH);
        }
    }
    const RacingModifyRecord *rm = car.getRacingmodifyRecord();
    if (rm != nullptr) {
        o.add(14, "downforce-f", N_("DOWNFORCE F"), car.clF, tuning_scale(p.downforce[0], rm->aeroFMin, rm->aeroFMax),
              rm->aeroFMin, rm->aeroFMax, TUNING_UNIT_HUNDREDTH);
        o.add(14, "downforce-r", N_("DOWNFORCE R"), car.clR, tuning_scale(p.downforce[1], rm->aeroRMin, rm->aeroRMax),
              rm->aeroRMin, rm->aeroRMax, TUNING_UNIT_HUNDREDTH);
    }
    const AsccRecord *asc = car.getASCCRecord();
    if (asc != nullptr)
        o.add(16, "asm", N_("ASM"), car.settingASCC, tuning_scale(sh.asm_, 1, asc->count0), 1, asc->count0,
              TUNING_UNIT_ASM);
    const TcsRecord *tcs = car.getTCSCRecord();
    if (tcs != nullptr) {
        /* stored reversed: the screen's level is count - stored, 0 .. count - 1 */
        const int shown = tuning_scale(sh.tcs, 0, tcs->count - 1);
        o.add(17, "tcs", N_("TCS"), car.settingTCSC, tcs->count - shown, 1, tcs->count, TUNING_UNIT_TCS, tcs->count);
    }
    const DrivetrainRecord *dt = car.getDrivetrainRecord();
    if (dt != nullptr)
        o.add(18, "vcd", N_("VCD (FRONT SHARE)"), car.param4WD, tuning_scale(sh.vcd, dt->vcdMin, dt->vcdMax),
              dt->vcdMin, dt->vcdMax, TUNING_UNIT_PERCENT);
    return o.n;
}

void tuning_setting_text(const TuningSetting &s, int v, char *buf, int size)
{
    int scaled = v, div = 1;
    switch (s.unit) {
    case TUNING_UNIT_TENTH: div = 10; break;
    case TUNING_UNIT_HUNDREDTH: div = 100; break;
    case TUNING_UNIT_THOUSANDTH: div = 1000; break;
    case TUNING_UNIT_TOE: scaled = (v - kToeZero) * 5; div = 10; break;
    case TUNING_UNIT_PERCENT: snprintf(buf, size, "%d %%", v); return;
    case TUNING_UNIT_ASM: snprintf(buf, size, "%d", v - 1); return;
    case TUNING_UNIT_TCS: snprintf(buf, size, "%d", s.aux - v); return;
    default: snprintf(buf, size, "%d", v); return;
    }
    const int a = scaled < 0 ? -scaled : scaled;
    const int digits = div == 10 ? 1 : div == 100 ? 2 : 3;
    snprintf(buf, size, "%s%d.%0*d", scaled < 0 ? "-" : "", a / div, digits, a % div);
}

#endif /* !_WIN32 */
