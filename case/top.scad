// Top: control plate, skirt, and bosses for both the panel board and the case screws.
// Printed face down.
include <common.scad>

right_labels = ["REC","RSMP","SKIP", "S/E","PTCH","BPM", "GATE","LOOP","REV", "A/F","B/G","C/H",
                "D/I","E/J","LINK", "HOLD","ROLL","STEP", "PATT","PLAY","CHOP", "SHFT","EXIT","C/D"];
fx_labels = ["FX1","FX2","FX3","FX4","FX5","MFX","BUS","INPUT"];
button_labels = concat(right_labels, fx_labels);
knob_labels = ["K1", "K2", "K3", "VOL"];
pad_rows = ["1 - 4", "5 - 8", "9 - 12", "13 - 16"];
engrave = 0.6;

module openings() {
    at_all(pads) rounded(pad_w+2*gap, pad_w+2*gap, pad_r+gap);
    at(sub_pad) rounded(sub_w+2*gap, sub_w+2*gap, sub_r+gap);
    at_all(buttons) rounded(cap_w+2*gap, cap_w+2*gap, cap_r+gap);
    at_all(concat(pots, [encoder])) circle(d = shaft_hole);
    at(status_led) circle(d = status_hole);
}

module window(extra) {
    e = 2*(screen_margin+extra);
    on_screen() translate([lit_dx, 0]) rounded(screen_lit[0]+e, screen_lit[1]+e, 1+extra);
}

// Keeps the glass from shifting. Open at the header end (flat cable) and at the module's
// screw heads. The plate itself stays clear of the glass: foam goes on its dark border.
module screen_rim() on_screen() {
    w = screen_glass[0]; h = screen_glass[1]; o = screen_rim_gap; t = 1.2;
    for (s = [-1, 1]) translate([glass_dx, s*(h/2+o+t/2)]) square([w-16, t], center = true);
    translate([glass_dx-w/2-o-t/2, 0]) square([t, h-16], center = true);
}

// Catches at the rear left, where no case screw fits: the rear plate's ribs pass through windows
// in the tongue. Push the top straight back onto them.
module latch_tabs() slab(latch_foot, z_split-tongue_h+0.01) intersection() {
    difference() { outline(wall+fit); outline(wall+fit+tongue_t); }
    for (x = hook_x) translate([x, margin-wall-fit-tongue_t-1]) square([hook_w, tongue_t+2]);
}
module latch_windows() for (x = hook_x)
    translate([x+(hook_w-latch_w)/2, margin-wall-fit-tongue_t-0.1, latch_z0])
        cube([latch_w, tongue_t+0.2, latch_z1-latch_z0]);

module labels() {
    for (i = [0:len(buttons)-1]) at(buttons[i])         // RSMP makes room for the status light
        translate([button_labels[i] == "RSMP" ? 1 : 0, 7.5]) label(button_labels[i], 2.6);
    // in front of the knobs and beside the sub pad, where the player can see them
    for (i = [0:3]) at(pots[i]) translate([0, -9.4]) label(knob_labels[i]);
    at(encoder) translate([0, -9.4]) label("ENC");
    at(sub_pad) translate([-sub_w/2-2.7, 0]) rotate(90) label("SUB");
    for (i = [0:3]) at([1.6, pads[4*i][1]]) rotate(90) label(pad_rows[i]);
}

module top() difference() {
    union() {
        slab(z_plate, z_top) difference() { outline(); openings(); window(0); }
        // skirt, tongue, button guides, bosses
        slab(z_split, z_plate) difference() { outline(); outline(wall+fit+tongue_t); }
        slab(z_split-tongue_h, z_split) difference() { outline(wall+fit); outline(wall+fit+tongue_t); }
        slab(z_panel_top+collar_bottom, z_plate) difference() {
            at_all(buttons) rounded(cap_w+2*gap+2*collar_t, cap_w+2*gap+2*collar_t, cap_r+gap+collar_t);
            openings();
        }
        slab(z_panel_top, z_plate) difference() {
            at_all(panel_holes) circle(boss_r);
            at_all(panel_holes) circle(d = insert_d);
        }
        slab(z_panel_top+insert_depth, z_plate) at_all(panel_holes) circle(boss_r);
        slab(z_panel_top+screen_standoff+screen_pcb_t+0.4, z_plate) screen_rim();
        latch_tabs();
        slab(z_panel_top+0.1, z_plate) at_all(not_at(inner_corners, panel_holes)) circle(3);
    }
    latch_windows();
    slab(z_top-engrave, z_top+1) labels();
    hull() {                                // 45 degree bevel around the screen
        slab(z_top-1.4, z_top-1.39) window(0);
        slab(z_top+0.1, z_top+0.11) window(1.5);
    }
}

module top_print() rotate([180, 0, 0]) translate([0, 0, -z_top]) top();
top_print();
