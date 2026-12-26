#include <stddef.h>

#include "fx_util.h"

/* Ids follow this order. New effects go at the end of their group or of the
 * list; projects store ids, so an order once released must not change. */
static const ps_fx_desc *const effects[] = {
    &ps_fx_filter_drive, &ps_fx_morph_filter, &ps_fx_isolator, &ps_fx_eq3,
    &ps_fx_wah,
    &ps_fx_overdrive,    &ps_fx_distortion,   &ps_fx_saturator,
    &ps_fx_bit_crusher,  &ps_fx_lofi,         &ps_fx_vinyl_a,  &ps_fx_vinyl_b,
    &ps_fx_cassette,
    &ps_fx_compressor,   &ps_fx_ducker,       &ps_fx_transient,
    &ps_fx_chorus,       &ps_fx_vintage_chorus, &ps_fx_flanger, &ps_fx_phaser,
    &ps_fx_tremolo,      &ps_fx_slicer,       &ps_fx_ring_mod,
    &ps_fx_sync_delay,   &ps_fx_tape_echo,    &ps_fx_control_delay,
    &ps_fx_pattern_delay, &ps_fx_reverse_delay, &ps_fx_cloud_delay,
    &ps_fx_room,         &ps_fx_plate,        &ps_fx_shimmer,
    &ps_fx_resonator,    &ps_fx_chord_resonator, &ps_fx_pitch_shifter,
    &ps_fx_loop_roll,    &ps_fx_scatter,         &ps_fx_tape_stop,
    &ps_fx_downer,       &ps_fx_back_spin,       &ps_fx_gate_stutter,
};

#define COUNT ((int)(sizeof effects / sizeof effects[0]))

_Static_assert(sizeof effects / sizeof effects[0] <= PS_FX_MAX,
               "too many effects");

const ps_fx_desc *ps_fx_get(int id) {
    return id >= 0 && id < COUNT ? effects[id] : NULL;
}

int ps_fx_count(bool input) {
    int n = 0;
    for (int i = 0; i < COUNT; i++) {
        n += input ? effects[i]->input_ok : effects[i]->bus_ok;
    }
    return n;
}
