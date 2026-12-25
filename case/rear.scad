// Rear plate: carries the jacks and slides into the base with the main board.
// Printed outer face down.
include <common.scad>

engrave = 0.6;
rear_h0 = floor_t+fit;
rear_h1 = z_split-fit;
label_z = 25.2;                    // above a 10.5 mm plug in the 3.5 mm jacks
label_pitch = 3.6;
shelf_x = [8, 64];                 // under the rear edge of the panel board, clear of the 6.35 jacks

function axis_z(kind) = z_main_top + (kind == "jack635" ? jack635_axis : kind == "trs35" ? trs35_axis
                                    : kind == "usb_c" ? usb_c_axis : power_axis);

// 2D frame seen from inside the case: x as the board, y = height. Labels are mirrored
// because they are read from outside.
module openings() for (p = rear_parts) translate([p[1], axis_z(p[2])]) {
    if (p[2] == "jack635") circle(d = jack635_hole);
    if (p[2] == "trs35") circle(d = trs35_hole);
    if (p[2] == "usb_c") rounded(usb_c_open[0], usb_c_open[1], 3);
    if (p[2] == "power") rounded(power_open[0], power_open[1], 1);
}
module rear_label(x, lines) for (i = [0:len(lines)-1])
    translate([x, label_z-label_pitch*i]) mirror([1, 0]) label(lines[i], 2.6);
module labels() {
    for (p = rear_parts) {
        if (p[3] == "MIDI IN") rear_label(p[1], ["MIDI", "IN"]);
        else if (p[3] == "MIDI OUT") rear_label(p[1], ["MIDI", "OUT"]);
        else if (p[3] != "PHONES") rear_label(p[1], [p[3]]);
    }
    for (p = rear_parts) if (p[2] == "power") {          // seen from the rear: left is off
        translate([p[1]+4.4, 18.6]) mirror([1, 0]) label("OFF", 2.6);
        translate([p[1]-4.2, 18.6]) mirror([1, 0]) label("ON", 2.6);
    }
    // one label between the two headphone jacks
    ph = [for (p = rear_parts) if (p[3] == "PHONES") p[1]];
    rear_label((ph[0]+ph[1])/2, ["PHONES"]);
}
// Ribs that reach through the top's tongue: no case screw fits at the rear left.
// They stand straight up from the inner face in printing.
// The tip reaches latch_lead beyond the tongue and is chamfered all round.
module catch_section(x, inset) translate([x+(hook_w-latch_w)/2+latch_play+inset, latch_z0+latch_drop+inset])
    square([latch_w-2*latch_play-2*inset, latch_rib_h-2*inset]);
module catches() for (x = hook_x) {
    tip = wall+fit+tongue_t+latch_lead;                     // plate z
    slab(wall-0.01, tip-latch_lead) catch_section(x, 0);
    hull() {
        slab(tip-latch_lead-0.01, tip-latch_lead) catch_section(x, 0);
        slab(tip-0.01, tip) catch_section(x, latch_lead);
    }
}

// z of this module: 0 at the outer face, wall at the inner face
module plate(inset) translate([-(margin-wall)+fit+inset, rear_h0+inset])
    square([panel_size[0]+2*(margin-wall)-2*fit-2*inset, rear_h1-rear_h0-inset]);
module rear_flat() {
    d = lip+fit;                        // the rim starts behind the lips
    difference() {
        union() {
            hull() {                    // 45 degrees, then a step of 0.5: prints without supports
                slab(0, 0.01) plate(rear_rim);
                slab(d-0.01, d) plate(rear_rim-d);
            }
            slab(d-0.01, wall) plate(0);
            // only the rim is this deep; the middle ends at the wall thickness
            slab(d-0.01, d+lip) difference() { plate(0); plate(rear_rim); }
        }
        slab(-1, wall+1) openings();
        slab(-1, engrave) labels();
    }
}
module rear_print() {
    rear_flat();
    slab(wall-0.01, margin+1.5) translate([shelf_x[0], z_panel-post_gap-2]) square([shelf_x[1]-shelf_x[0], 2]);
    catches();
}
rear_print();
