/* pc_tuning_rules.cpp - the tuning advisor's own tables (pc_tuning_rules.h).
 * No original: new PC code, Linux only. */
#ifndef _WIN32
#include "game/app/pc_tuning_rules.h"
#include "game/data/T482_car_equipments.h"       /* CarEquipments, the part ids, the part records */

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

#endif /* !_WIN32 */
