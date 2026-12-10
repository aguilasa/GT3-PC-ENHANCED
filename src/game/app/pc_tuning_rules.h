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
 *   turbo 4 carry a car control warning).
 * - The setting proposals: a profile per course and the shared rules,
 *   mapped onto each setting's range (below). */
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

/* ---- the setting proposals (the SETTINGS tab) ---------------------------
 * A profile per course (its base label, "r_" dropped), plus GENERAL (no
 * event, or a course without a row) and DIRT (any dirt course).  Each
 * figure is a step of 1 .. 5 on the setting's own range, front and rear
 * apart where the course wants a bias: 1 the softest / lowest / shortest /
 * least, 5 the stiffest / highest / longest / most.  The step becomes a
 * value as v = lo + round((q - 1) / 4 x (hi - lo)), clamped to lo .. hi.
 *
 * Rules every profile shares:
 * - rebound about twice the bound (the bound taken from the lower half of
 *   its range so that twice it still fits);
 * - camber: front 3.0 .. 4.5 deg by the profile's camber step, rear 2.5;
 * - toe zero (the stored 0x80);
 * - LSD moderate (initial and deceleration low, acceleration middle; a
 *   step more acceleration on dirt);
 * - VCD: on tarmac towards the rear, on dirt even (the setting is the front
 *   axle's share of the torque, 50 = even: see kTuningVcdIsFrontShare);
 * - the auto gear level: step 1 the shortest (sport) .. 5 the longest
 *   (wide); the Test Course never gets the longest;
 * - the final gear stays as it is (shown, never changed). */
struct TuningProfile {
    const char *label;                  /* base course label, "GENERAL" or "DIRT" */
    signed char spring[2];              /* [0] front, [1] rear */
    signed char height[2];
    signed char damper[2];              /* sports / semi-racing damper, full custom bound */
    signed char stabilizer[2];
    signed char brake[2];
    signed char downforce[2];
    signed char gear;                   /* the auto gear level */
    signed char camber;                 /* front camber: 1 = 3.0 deg .. 5 = 4.5 deg */
    bool dirt;
    bool notLongestGear;                /* never the auto level's maximum */
};

/* The profile of `label' (a course's base label, "GENERAL" or "DIRT");
 * GENERAL when the table has no row for it (*found false). */
const TuningProfile &tuning_profile(const char *label, bool *found);

/* lo + round((q - 1) / 4 x (hi - lo)), clamped to lo .. hi (q 1 .. 5). */
int tuning_scale(int q, int lo, int hi);

/* How a setting's stored value reads on the Settings screen. */
enum TuningUnit {
    TUNING_UNIT_PLAIN,                  /* the number */
    TUNING_UNIT_TENTH,                  /* x 0.1 (spring rate, camber) */
    TUNING_UNIT_HUNDREDTH,              /* x 0.01 (downforce) */
    TUNING_UNIT_THOUSANDTH,             /* x 0.001 (gear ratios) */
    TUNING_UNIT_TOE,                    /* (v - 0x80) x 0.5 */
    TUNING_UNIT_PERCENT,                /* "v %" (VCD) */
    TUNING_UNIT_ASM,                    /* level v - 1 */
    TUNING_UNIT_TCS                     /* level count - v (aux: count) */
};

/* One adjustable setting of the car: its stored value now, the proposal,
 * and the range the Settings screen allows (stored units). */
struct TuningSetting {
    int adjust;                         /* its TuningAdjust bit index */
    const char *key;                    /* the log's name ("spring-f") */
    const char *label;                  /* the panel's (English, N_ marked) */
    int cur, sug, lo, hi;
    int unit;                           /* TuningUnit */
    int aux;
};

/* The settings of `car' its fitted parts unlock (tuning_adjust_mask), each
 * side whose range is a single value left out, with the proposal of
 * profile `p', into out[0 .. max - 1]; returns how many.  Reads the car
 * only (the auto gear's ratios through getSpec and gear_auto_ratios, as the
 * Settings screen's level slider sets them). */
int tuning_settings(CarEquipments &car, const TuningProfile &p, TuningSetting *out, int max);

/* Stored value v of `s' as the Settings screen shows it ("4.5", "-0.5",
 * "3.250", "40 %"), integers only. */
void tuning_setting_text(const TuningSetting &s, int v, char *buf, int size);

/* The VCD setting is the front axle's share of the drive torque (T293
 * drivetrain_layout: awdSplit x 0.01 is the front torque asked for, T344;
 * 50 and over lock the centre): a higher number sends more to the front. */
constexpr bool kTuningVcdIsFrontShare = true;

#endif /* !_WIN32 */

#endif /* GAME_APP_PC_TUNING_RULES_H */
