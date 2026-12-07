/* pc_tuning_rules.h - PC (no original; Linux only: the whole module is left
 * out of the Windows build): the tuning advisor's own tables.
 *
 * - The English name of each part id (CarEquipments::getPartFullName gives
 *   the EUC-JP one).
 * - The settings a car's fitted parts let the player adjust: own copies of
 *   T084's can_adjust_* rules (the fitted part's record has a range that
 *   is not a single value), on any CarEquipments instead of the setting
 *   car, with the records checked for NULL.
 * - The purchase priorities of the value filter (the tuning guides' order,
 *   as our own table): first the cheap parts that pay the most (racing
 *   chip, weight reduction 1 and 2, racing muffler, port polish, racing
 *   flywheel, triple plate clutch, carbon propeller shaft, racing
 *   intercooler), then the parts that unlock settings (fully customizable
 *   suspension, transmission and LSD, brake controller, VCD, AYC), last
 *   the expensive power (NA tune 2 / 3, turbo 2 / 3 / 4; NA tune 3 and
 *   turbo 4 carry a car control warning). */
#ifndef GAME_APP_PC_TUNING_RULES_H
#define GAME_APP_PC_TUNING_RULES_H

#ifndef _WIN32

class CarEquipments;

/* The English name of part id `part' (0 .. PART_COUNT - 1), "?" otherwise. */
const char *tuning_part_name(int part);

/* The settings (bits of tuning_adjust_mask). */
enum TuningAdjust {
    TUNING_ADJ_SPRING      = 1 << 0,    /* spring rate */
    TUNING_ADJ_HEIGHT      = 1 << 1,    /* ride height */
    TUNING_ADJ_DAMPER      = 1 << 2,    /* damper (sports / semi racing suspension) */
    TUNING_ADJ_BOUND       = 1 << 3,    /* bound / rebound (fully customizable suspension) */
    TUNING_ADJ_CAMBER      = 1 << 4,
    TUNING_ADJ_TOE         = 1 << 5,
    TUNING_ADJ_STABILIZER  = 1 << 6,
    TUNING_ADJ_BRAKE       = 1 << 7,    /* brake balance */
    TUNING_ADJ_LSD_INITIAL = 1 << 8,
    TUNING_ADJ_LSD_ACCEL   = 1 << 9,
    TUNING_ADJ_LSD_DECEL   = 1 << 10,
    TUNING_ADJ_FINAL       = 1 << 11,   /* final gear */
    TUNING_ADJ_AUTO_GEAR   = 1 << 12,   /* the transmission's auto level */
    TUNING_ADJ_GEARS       = 1 << 13,   /* each gear ratio (fully customizable transmission) */
    TUNING_ADJ_AERO        = 1 << 14,   /* downforce */
    TUNING_ADJ_AYC         = 1 << 15,
    TUNING_ADJ_ASM         = 1 << 16,
    TUNING_ADJ_TCS         = 1 << 17,
    TUNING_ADJ_VCD         = 1 << 18,
    TUNING_ADJ_COUNT       = 19
};

/* The TuningAdjust bits of the settings car's fitted parts let the player
 * adjust. */
unsigned tuning_adjust_mask(CarEquipments &car);

/* The short name of TuningAdjust bit i (0 .. TUNING_ADJ_COUNT - 1). */
const char *tuning_adjust_name(int i);

/* Writes the names of the bits of `mask' ("spring,height", "-" for none)
 * into buf. */
void tuning_adjust_text(unsigned mask, char *buf, int size);

/* The value filter's tiers (ascending order of the list). */
enum TuningTier {
    TUNING_TIER_VALUE  = 0,             /* the guides' cheap power and weight, by rank */
    TUNING_TIER_UNLOCK = 1,             /* the parts that unlock settings */
    TUNING_TIER_OTHER  = 2,             /* every other part */
    TUNING_TIER_POWER  = 3              /* the expensive power, last */
};

/* The tier of part id `part' and its rank within the tier (0 first). */
struct TuningPriority {
    int tier;
    int rank;
    bool controlWarning;                /* NA tune 3, turbo 4: harder to drive */
};
TuningPriority tuning_priority(int part);

/* The tyre parts (front and rear, 0x38 .. 0x4D): left to the tyre advice. */
bool tuning_is_tire(int part);

#endif /* !_WIN32 */

#endif /* GAME_APP_PC_TUNING_RULES_H */
