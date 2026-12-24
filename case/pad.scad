// Pad: one piece of translucent TPU, printed face down.
// Four angled legs hold the plunger pad_rest_gap above the Velostat. A hit bends the
// legs, the plunger lands flat on the electrode ring, and the legs lift it again.
// Tabs under the plate keep the pad in. A bore over the LED lets the light through.
include <common.scad>

part = "pad";                      // "pad" or "pad_sub"

leg_t = 0.8;
leg_w = 3;
leg_h = 4.9;                       // where the legs join the plunger
face_t = 3;                        // over the LED bore
flange_t = 2;
flange_out = 1.2;
bore_d = velostat_hole;

contact_z = velostat_t + pad_rest_gap;             // above the panel board, at rest
face_z = z_top - z_panel_top + pad_proud;
flange_top = plate_gap - gap;

// Frame of these modules: z = 0 on the panel board, pad centred on the origin.
module pad_at_rest(face, r, contact, foot) difference() {
    union() {
        hull() {                                    // finger surface with a small bevel
            slab(flange_top-flange_t, face_z-0.8) rounded(face, face, r);
            slab(face_z-0.01, face_z) rounded(face-1.6, face-1.6, r-0.8);
        }
        slab(contact_z, flange_top-flange_t+0.01) rounded(contact, contact, r-1.5);
        slab(flange_top-flange_t, flange_top) for (a = [0, 90]) rotate(a)
            square([face+2*flange_out, face*2/3], center = true);
        for (a = [0:90:270]) rotate(a) translate([0, leg_w/2, 0]) rotate([90, 0, 0])
            linear_extrude(leg_w) polygon([
                [foot-leg_t/2, 0.02], [foot+leg_t/2, 0.02],
                [contact/2+0.2, leg_h], [contact/2-0.5, leg_h], [contact/2-0.5, leg_h-0.8]]);
    }
    slab(-1, face_z-face_t) circle(d = bore_d);
}

module pad() pad_at_rest(pad_w, pad_r, electrode_w-0.4, 13.7);
module pad_sub() pad_at_rest(sub_w, sub_r, sub_electrode_w-0.4, 11.2);

module pad_print() rotate([180, 0, 0]) translate([0, 0, -face_z])
    if (part == "pad") pad(); else pad_sub();
pad_print();
