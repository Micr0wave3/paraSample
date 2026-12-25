// Button cap, printed face down. It rests on the switch; the collar under the plate guides it
// and the tabs stop it from lifting or tilting. lightguide.scad fills the notch at the rear.
include <common.scad>
use <lightguide.scad>

cap_bottom = switch_h + 0.02;          // above the panel board
cap_top = z_top - z_panel_top + cap_proud;
cap_tab_z = 3.9;                       // stays above the switch body when pressed
cap_tab_w = 5;
cap_tab_flat = 0.4;                   // level top of a tab, meets the collar

module cap() difference() {
    union() {
        hull() {
            slab(cap_bottom, cap_top-0.5) rounded(cap_w, cap_w, cap_r);
            slab(cap_top-0.01, cap_top) rounded(cap_w-1, cap_w-1, cap_r-0.5);
        }
        for (a = [0, 180, 270]) along_side(a, cap_tab_w)
            tab_profile(cap_w/2, cap_w/2+tab_out, cap_tab_z, cap_w/2+gap, collar_bottom, cap_tab_flat);
    }
    slab(0, cap_top+1) offset(delta = 0.1) guide_section(1);
}
module cap_print() rotate([180, 0, 0]) translate([0, 0, -cap_top]) cap();
cap_print();
