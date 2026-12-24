// Rear plate: carries the jacks and slides into the base with the main board.
// Printed outer face down.
include <common.scad>

lip = 1.2;
engrave = 0.6;
rear_h0 = floor_t+fit;
rear_h1 = z_split-fit;
label_z = 24.4;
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
module plug_recesses() for (p = rear_parts) if (p[2] == "trs35")
    translate([p[1], axis_z(p[2])]) circle(d = trs35_plug_d+1);

module rear_label(x, lines) for (i = [0:len(lines)-1])
    translate([x, label_z-4.1*i]) mirror([1, 0]) label(lines[i], 2.6);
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
// Pockets for the hooks of the top.
module hook_pockets() for (x = hook_x) translate([x-0.5, z_split-tongue_h-0.2]) square([hook_w+1, 1.8]);

// z of this module: 0 at the outer face, wall at the inner face
module middle() translate([2-(margin-wall)+fit, floor_t+2+fit])
    square([panel_size[0]+2*(margin-wall)-4-2*fit, rear_h1-floor_t-2-fit]);
module rear_flat() {
    w = panel_size[0]; m = margin-wall;
    slab(0, engrave) difference() {
        middle(); openings(); labels();
    }
    slab(engrave, wall) difference() {
        translate([2-m+fit, floor_t+2+fit]) square([w+2*m-4-2*fit, rear_h1-floor_t-2-fit]);
        openings();
    }
    slab(lip+fit, 2*lip+fit) difference() {
        translate([-m+fit, rear_h0]) square([w+2*m-2*fit, rear_h1-rear_h0]);
        // only the rim is this deep; the middle ends at the wall thickness
        translate([2-m+fit, floor_t+2+fit]) square([w+2*m-4-2*fit, 100]);
    }
    slab(lip+fit, wall) difference() {
        translate([-m+fit, rear_h0]) square([w+2*m-2*fit, rear_h1-rear_h0]);
        openings();
    }
}
module rear_print() difference() {
    union() {
        rear_flat();
        slab(wall-0.01, margin+1.5) translate([shelf_x[0], z_panel-post_gap-2]) square([shelf_x[1]-shelf_x[0], 2]);
    }
    slab(wall-hook_reach-fit, wall+0.3) hook_pockets();
    slab(-1, wall/2) plug_recesses();
}
rear_print();
