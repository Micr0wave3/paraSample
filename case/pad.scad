// Pad: one piece of translucent TPU, printed face down.
// Four legs hold the plunger pad_rest_gap above the Velostat. A hit bends the legs, the plunger
// lands flat on the electrode ring, and the legs lift it again. Each leg is a diamond of two
// mirrored strips between a tab and a flat foot: their sideways forces cancel inside the leg, so
// the force does not depend on how well the foot grips. All slopes are 45 degrees.
// Tabs under the plate keep the pad in. A bore over the LED lets the light through.
include <common.scad>

part = "pad";                      // "pad" or "pad_sub"

face_t = 3;                        // over the LED bore
bore_d = velostat_hole;

contact_z = velostat_t + pad_rest_gap;             // above the panel board, at rest
face_z = z_top - z_panel_top + pad_proud;
flange_top = plate_gap - gap;

// Frame of these modules: z = 0 on the panel board, pad centred on the origin.
module leg() translate([-leg_w/2, 0, 0]) rotate([90, 0, 90]) linear_extrude(leg_w) {
    out = (leg_top-foot_t)/2;
    half = leg_t/sqrt(2);                   // half the strip's thickness, measured level
    translate([-foot_w/2, 0.02]) square([foot_w, foot_t-0.02]);
    for (s = [-1, 1]) scale([s, 1]) polygon([
        [leg_a-half, foot_t-0.01], [leg_a+half, foot_t-0.01], [leg_a+out+half, foot_t+out],
        [leg_a+half, leg_top+0.01], [leg_a-half, leg_top+0.01], [leg_a+out-half, foot_t+out]]);
}
module pad_at_rest(face, r, contact, foot) difference() {
    union() {
        hull() {                                    // finger surface with a small bevel
            slab(flange_top-flange_t, face_z-0.8) rounded(face, face, r);
            slab(face_z-0.01, face_z) rounded(face-1.6, face-1.6, r-0.8);
        }
        slab(contact_z, flange_top-flange_t+0.01) rounded(contact, contact, r-1.5);
        for (a = [0:90:270]) {
            along_side(a, face*2/3) tab_profile(face/2, face/2+flange_out, flange_top-flange_t,
                                                face/2+gap, plate_gap);
            rotate(a) translate([foot, 0, 0]) leg();
        }
    }
    slab(-1, face_z-face_t) circle(d = bore_d);
}

module pad() pad_at_rest(pad_w, pad_r, electrode_w-0.4, foot_r);
module pad_sub() pad_at_rest(sub_w, sub_r, sub_electrode_w-0.4, sub_foot_r);

module pad_print() rotate([180, 0, 0]) translate([0, 0, -face_z])
    if (part == "pad") pad(); else pad_sub();
pad_print();
