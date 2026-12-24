// Knobs for the Alps D shafts, printed face down. The pointer of the pot knob is opposite the
// shaft's flat: the pot's drawing shows the flat at 30 degrees when fully anticlockwise.
include <common.scad>

part = "knob_pot";                  // "knob_pot" or "knob_encoder"

knob_gap = 1.0;                     // to the top surface
enc_knob_gap = knob_gap + 0.2;      // still clear when pushed
shaft_fit = 0.1;
face = z_top - z_panel_top;         // top surface above the panel board

// z = 0 on the panel board. Drawn in the middle of the travel: pointer to the rear, flat to the front.
module knob(h0, collar_top, flat_z, shaft_top, pointer) rotate(180) {
    h1 = shaft_top + 2.3;
    difference() {
        hull() {
            slab(h0, h1-1) circle(d = knob_d);
            slab(h1-0.01, h1) circle(d = knob_d-2);
        }
        slab(0, collar_top) circle(d = shaft_hole+0.6);
        slab(0, flat_z) circle(d = shaft_d+0.3);
        slab(0, shaft_top+0.3) intersection() {
            circle(d = shaft_d+shaft_fit);
            translate([-5, -10+shaft_flat-shaft_d/2+shaft_fit]) square([10, 10]);
        }
        for (a = [0:30:330]) rotate(a) translate([0, knob_d/2+0.6, h0-1]) cylinder(d = 2, h = 40);
        if (pointer) slab(h1-0.8, h1+1) translate([-0.6, -knob_d/2-1]) square([1.2, 6]);
        else slab(h1-0.6, h1+1) translate([0, -knob_d/2+3.2]) circle(d = 2.4);
    }
}
pot_top = pot_h + 2.3;
enc_top = encoder_h + 2.3;
module knob_pot() knob(face+knob_gap, pot_collar_h+0.6, pot_h-pot_flat_l+0.3, pot_h, true);
module knob_encoder() knob(face+enc_knob_gap, enc_collar_h+enc_travel+0.6, encoder_h-enc_flat_l+0.3, encoder_h, false);

module knob_print() rotate([180, 0, 0])
    if (part == "knob_pot") translate([0, 0, -pot_top]) knob_pot();
    else translate([0, 0, -enc_top]) knob_encoder();
knob_print();
