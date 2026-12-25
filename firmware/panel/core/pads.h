#ifndef PADS_H
#define PADS_H

/* Turns pad readings into hits, pressure and releases.
 *
 * Portable: no heap, no global state, no double, no SDK. Call pads_scan every
 * 500 us with one 12-bit reading per pad. Pads 0-15 are a 4 x 4 grid, row by
 * row, read through a multiplexer in that order; pad 16 stands alone.
 *
 * The pad is a sprung plunger that rests just above the Velostat and needs 0.4
 * to 0.9 N to touch it. At rest the reading is open, close to 0. "Force" here
 * is what reaches the sheet; a tap too light to touch it cannot be seen.
 *
 * How a hit is recognised. Each reading is converted from divider voltage to
 * force, where 0 is the resting level and 1 the calibrated full force. A hit
 * is a sharp rise of that force above where it has recently been, not a
 * crossing of a fixed level, so a resting hand, a sheet that is still
 * recovering, drift and a stuck pad neither cause hits nor block them. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ps_link.h"

#define PADS_COUNT PS_LINK_PADS
#define PADS_GRID 4 /* pads 0-15 are GRID x GRID */
#define PADS_SCANS_PER_S 2000

/* ---- tuning ------------------------------------------------------------
 *
 * NOT PROVEN ON HARDWARE. Every value was chosen against the simulator in
 * tests/pad_sim.h. Forces are fractions of full force, times are in scans of
 * 0.5 ms, readings are 12-bit counts. */

/* Hit detection */
#define PADS_NOISE_MARGIN 8.0f    /* threshold, in rms noise */
#define PADS_THRESHOLD_MIN 48.0f  /* and never below this many counts */
#define PADS_FORCE_MIN 0.004f     /* nor below this force, at sensitivity 64 */
#define PADS_LEVEL_PART 0.25f     /* extra rise needed, per force present */
#define PADS_HELD_EXTRA 0.02f     /* extra rise needed while held */
#define PADS_FOLLOW_UP 0.08f      /* per scan: "recently" is about 6 ms */
#define PADS_FOLLOW_DOWN 0.25f    /* per scan: 2 ms */
#define PADS_WINDOW 3             /* velocity window: 1.5 ms */
#define PADS_WINDOW_EARLY 0.6f    /* one scan less if the scan before the first
                                   * was already above this part of it */
#define PADS_WINDOW_ABOVE 2       /* readings above the threshold in it */
#define PADS_STILL_RISING 0.25f   /* rise in the last scan, of the peak, above
                                   * which the peak must still be coming; */
#define PADS_STILL_ADD 0.80f      /* this part of the excess is added */
#define PADS_HOLD_OFF 36          /* 18 ms from one hit to the next: bounce */
#define PADS_FORCE_MAX 4.0f       /* force is cut off here */

/* Crosstalk: rises up to these parts of a neighbour's rise are ignored */
#define PADS_CROSS_SIDE 0.18f     /* neighbour in the same row or column */
#define PADS_CROSS_DIAGONAL 0.09f
#define PADS_CROSS_MOST 0.66f     /* all together, of the strongest one */
#define PADS_CROSS_FADE 0.88f     /* per scan: a rise is remembered in full for
                                   * 1 ms, then for about 4 ms more */
#define PADS_MUX_RESIDUE 0.05f    /* of the channel read before, in counts */

/* Release */
#define PADS_RELEASE_PART 0.5f    /* release level, of the hit threshold */
#define PADS_RELEASE_SCANS 20     /* 10 ms below it */
#define PADS_SHEET_PART 0.08f     /* or below this part of the peak, */
#define PADS_SHEET_FADE 0.9967f   /* which fades in 150 ms: slow recovery */
#define PADS_STUCK_SCANS (30 * PADS_SCANS_PER_S) /* no movement: let go */
#define PADS_STUCK_MOVE 0.1f      /* movement: this part of the force */

/* Pressure */
#define PADS_PRESSURE_SCANS 20    /* 10 ms apart: 100 a second */
#define PADS_PRESSURE_STEP 2      /* smallest change sent */
#define PADS_PRESSURE_SMOOTH 0.1f /* per scan */

/* Resting level, in counts */
#define PADS_REST_WAIT PADS_SCANS_PER_S /* idle this long before it adapts */
#define PADS_REST_RATE (1.0f / 4000.0f) /* per scan: 2 s */
#define PADS_REST_UP 4.0f         /* at most this much per second */
#define PADS_REST_DOWN 100.0f
#define PADS_REST_RANGE 160.0f    /* at most this far above the calibration */

/* Defaults for a panel that has never been calibrated */
#define PADS_DEFAULT_REST 0
#define PADS_DEFAULT_NOISE 8
#define PADS_DEFAULT_FULL 3400
#define PADS_DEFAULT_SENSITIVITY 64

/* Calibration */
#define PADS_CAL_SETTLE_SCANS (1 * PADS_SCANS_PER_S) /* to take hands off */
#define PADS_CAL_REST_SCANS (1 * PADS_SCANS_PER_S)
#define PADS_CAL_REST_MAX 400     /* resting above this: stuck or pressed */
#define PADS_CAL_NOISE_MAX 24     /* noisier than this: touched or broken */
#define PADS_CAL_NOISE_PEAK 3.5f  /* a noise peak in rms, over the resting */
#define PADS_CAL_PRESSES 3        /* the middle one counts */
#define PADS_CAL_PRESS_ON 600     /* a press starts at this reading, */
#define PADS_CAL_PRESS_RISE 2.0f  /* and this many times the lowest since */
#define PADS_CAL_PRESS_OFF 0.25f  /* and ends at this part of its peak */
#define PADS_CAL_FULL_MIN 1200    /* weaker presses are not counted */
#define PADS_CAL_FULL_MAX 4050    /* above this: shorted */
#define PADS_CAL_SAG 16           /* counts below resting: was pressed */
#define PADS_CAL_WAIT_SCANS (30 * PADS_SCANS_PER_S) /* for a press */

/* ---- calibration data and settings ------------------------------------- */

/* One pad. rest, noise and full are readings in 1/16 count. The settings are
 * those of the link's PAD_SETTINGS. */
typedef struct {
    uint16_t rest;  /* untouched */
    uint16_t noise; /* rms, untouched */
    uint16_t full;  /* at full force */
    uint8_t sensitivity;    /* 0-127; 64 is neutral, 32 more doubles it */
    uint8_t curve;          /* ps_link_curve */
    uint8_t fixed_velocity; /* 0 = velocity sensitive, else 1-127 */
    bool pressure;          /* give pressure events */
} pad_cal;

/* Playable values for a panel that has never been calibrated. */
void pads_cal_defaults(pad_cal cal[PADS_COUNT]);

/* Calibration as stored in flash: version, readings of every pad, CRC-32.
 * The settings are not in it: the main board owns them and sends them at
 * start. */
#define PADS_CAL_VERSION 1
#define PADS_CAL_BYTES (2 + 6 * PADS_COUNT + 4)
void pads_cal_save(uint8_t out[PADS_CAL_BYTES], const pad_cal cal[PADS_COUNT]);

/* Fills cal with default settings and the stored readings. If the version,
 * the CRC or any value is wrong it gives the defaults and returns false. */
bool pads_cal_load(pad_cal cal[PADS_COUNT], const uint8_t in[PADS_CAL_BYTES]);

/* ---- playing ----------------------------------------------------------- */

typedef enum {
    PAD_EVENT_HIT,      /* value: velocity, 1-127 */
    PAD_EVENT_PRESSURE, /* value: 0-127; 0 is understood at each hit */
    PAD_EVENT_RELEASE   /* value: 0 */
} pad_event_type;

typedef struct {
    uint8_t pad, type, value;
} pad_event;

/* State of one pad. Forces are fractions of full force. */
typedef struct {
    /* from the calibration and settings */
    float rest;         /* resting level, as a conductance (see pads.c) */
    float rest_max;
    float gain;         /* conductance to force, */
    float per_gain;     /* and back */
    float noise;        /* smallest noise-proof rise at rest, conductance */
    float sensitivity;
    float force_min;

    /* following the reading */
    float force;
    float low;          /* where the force has recently been */
    float rise;         /* recent rise above it, remembered for neighbours */
    float rises[2];     /* the rises one and two scans ago */
    float ref;          /* as low, but follows at once during hold-off */
    uint16_t idle;      /* scans since anything happened */
    bool primed;        /* has had its first reading */

    /* a possible hit */
    uint8_t window;     /* scans left, 0 if none */
    uint8_t taken;      /* readings in the window so far */
    bool early;         /* the reading before was almost above the threshold */
    float from, need;   /* force before it, and the rise needed */
    float seen[PADS_WINDOW + 1]; /* the rise in each reading */

    /* a hit being held */
    bool held;
    bool let_go;        /* release at the next scan */
    uint8_t hold_off;
    uint8_t below;
    uint8_t pressure_wait, pressure_sent;
    float base;         /* force before the hit */
    float release_at;
    float sheet;        /* what a slow sheet may still show */
    float smooth;
    float still_at;
    uint32_t still;
} pad_state;

typedef enum { PAD_CAL_OFF, PAD_CAL_REST, PAD_CAL_PRESS } pad_cal_phase;

typedef struct {
    uint8_t phase;  /* pad_cal_phase */
    uint8_t status; /* ps_link_calibrate_state */
    bool tell;      /* status not yet handed out */
    uint8_t presses;
    bool down, beaten;
    uint16_t settle; /* scans before the resting level is measured */
    uint16_t hi;
    uint32_t n, sum;
    uint64_t squares;
    float rest, noise; /* counts */
    float slow;        /* counts, smoothed */
    float last, low, peak; /* conductance */
    float press[PADS_CAL_PRESSES];
} pad_cal_run;

typedef struct {
    pad_cal cal[PADS_COUNT];
    pad_state pad[PADS_COUNT];
    pad_cal_run run[PADS_COUNT];
    uint32_t cal_wait; /* scans since the last progress */
    bool cal_all;      /* calibrating all: no pad gives hits */
    bool cal_changed;
} pads;

/* Call once at start. Values that make no sense are replaced by defaults. */
void pads_init(pads *p, const pad_cal cal[PADS_COUNT]);

/* Applies new settings, also while the pad is held: the hold, its pressure
 * and its release carry on. */
void pads_settings(pads *p, const ps_msg_pad_settings *m);

/* Takes one reading per pad and writes at most one event per pad, hits first.
 * Returns the number of events. The work has a fixed limit: with every pad in
 * its longest path about 400 instructions each, 7000 for 17, which is roughly
 * 15% of one RP2350 core at 150 MHz and 2 kHz (estimated from the compiled
 * code, not measured).
 *
 * A hit is reported PADS_WINDOW scans after the first reading above the
 * threshold. A hit on a pad that is still held replaces the one before: one
 * release then ends both. Every hit is followed by a release. */
int pads_scan(pads *p, const uint16_t raw[PADS_COUNT],
              pad_event out[PADS_COUNT]);

/* The rise above the resting level that starts a hit, in counts. */
float pads_threshold(const pads *p, unsigned pad);

/* ---- calibrating ---------------------------------------------------------
 *
 * Within a second of a start the pads must be let go, and then stay untouched
 * for another. Then each is pressed or struck at full force three times, in
 * any order. A pad is done after its third press. It fails, and keeps its old
 * calibration, if it reads too high or too unsteady while it should be
 * untouched, or gets no press for 30 seconds (disconnected or stuck).
 *
 * Every 500 us, while pads_calibrating() is true, call pads_calibrate and then
 * pads_scan with the same readings. A pad being calibrated gives no hits, and
 * its release if it was held. The others can be played, except that while all
 * are calibrated none plays until the last is done or has failed. */

/* pad: 0-16 or PS_LINK_PAD_ALL. Starting again restarts the pad. */
void pads_calibrate_start(pads *p, uint8_t pad);
void pads_calibrate(pads *p, const uint16_t raw[PADS_COUNT]);
bool pads_calibrating(const pads *p);

/* Ends calibration; pads not done yet fail. Call it when pads_calibrating()
 * turns false, or earlier to stop. Copies all calibrations and settings to
 * cal, and returns true if any reading changed and should be stored. */
bool pads_calibrate_finish(pads *p, pad_cal cal[PADS_COUNT]);

/* Back to the default readings, at once. Settings stay. Then call
 * pads_calibrate_finish as above. */
void pads_calibrate_reset(pads *p, uint8_t pad);

/* Hands out one CALIBRATE_STATUS message that is due; false if none is. */
bool pads_calibrate_status(pads *p, ps_msg_calibrate_status *out);

#endif
