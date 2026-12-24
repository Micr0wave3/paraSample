// Clear bar from the LED beside each switch to the top of its cap. It is glued into the cap's
// notch, moves with it, and carries the cap's rear tab. Printed lying on its inner face.
include <common.scad>

guide_bottom = button_led_h + cap_travel + 0.4;    // above the panel board
guide_top = z_top - z_panel_top + cap_proud;
guide_inner = 3.4;                                 // clears the switch body (3.0)
guide_tab_z = collar_bottom - gap - tab_t;

// Dovetail: it cannot fall out sideways. more extends it past the cap's edge.
module guide_section(more = 0) {
    polygon([[-2.8, guide_inner], [2.8, guide_inner], [2.2, cap_w/2], [-2.2, cap_w/2]]);
    if (more > 0) translate([-2.2, cap_w/2-0.01]) square([4.4, more]);
}
module lightguide() {
    difference() {
        slab(guide_bottom, guide_top) guide_section();
        // follow the bevel of the cap
        translate([0, cap_w/2, guide_top]) rotate([45, 0, 0]) cube([10, 0.7, 0.7], center = true);
    }
    slab(guide_tab_z, guide_tab_z+tab_t) translate([-2, guide_inner]) square([4, cap_w/2-guide_inner+tab_out]);
    slab(switch_h-1.3, switch_h) translate([-3.8, guide_inner]) square([7.6, cap_w/2-guide_inner]);
}
module lightguide_print() translate([0, 0, -guide_inner]) rotate([90, 0, 0]) lightguide();
lightguide_print();
