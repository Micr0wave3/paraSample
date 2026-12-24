// Base: floor, walls, and posts that carry pad hits straight into the floor.
include <common.scad>

rib_t = 1.6;
rib_z = 10;

module base_outline() difference() {
    outline(); outline(wall);
    // open rear, filled by rear.scad
    translate([-margin+wall, -(margin-wall)-0.01]) square([panel_size[0]+2*(margin-wall), 10]);
}

module rear_channel() {
    w = panel_size[0];
    // Outer lips at both ends and along the floor. They follow the rear plate's sloped rim.
    wide = rear_rim+fit-fit*sqrt(2);
    module lip_section() polygon([[-0.01, 0], [wide, 0], [wide-lip, lip], [-0.01, lip]]);
    for (s = [0, 1]) translate([s*w, margin, floor_t-0.01]) mirror([s, 0, 0])
        translate([-margin+wall, 0]) linear_extrude(z_split-floor_t+0.01) mirror([0, 1]) lip_section();
    translate([-margin+1, margin, floor_t]) rotate([90, 0, 90]) linear_extrude(w+2*margin-2)
        rotate(90) lip_section();
    slab(floor_t-0.01, z_split-tongue_h-0.3) {      // inner ribs at both ends
        translate([-margin+wall-0.01, -0.3]) square([1.3, 1.5]);
        translate([w+margin-wall-1.3+0.01, -0.3]) square([1.3, 1.5]);
    }
    slab(floor_t-0.01, z_main-0.6)                  // inner rib along the floor
        translate([-margin+1.5, 0]) square([w+2*margin-3, lip]);
}

module rib_lines() intersection() {
    outline(1);
    union() {
        xs = [for (c = pad_corners) c[0]]; ys = [for (c = pad_corners) c[1]];
        for (y = unique([for (v = ys) [0, v]])) translate([-margin, -y[1]-rib_t/2])
            square([max(xs)+margin, rib_t]);
        for (x = unique([for (v = xs) [v, 0]])) translate([x[0]-rib_t/2, -panel_size[1]-margin])
            square([rib_t, panel_size[1]+margin-min(ys)]);
    }
}

module floor_vents() difference() {
    for (x = [24:8:152]) for (y = [16, 48]) at([x, y]) square([2, 18], center = true);
    at_all(concat(long_holes, sub_posts)) circle(7);
    at_all(main_mounts) translate([0, -main_dy]) circle(6);
}

// Slots through a side wall. x is the wall, ys the slot centres.
module side_slots(x, ys, z0, z1) for (y = ys)
    translate([x-5, -y-1, z0]) cube([10, 2, z1-z0]);

module sd_opening() {
    w = sd_window[0]; h = sd_window[1];
    // sloped shoulders keep the bridged roof under 10 mm
    at([0, sd_y+main_dy]) translate([-margin-1, 0, z_main_top+1]) rotate([90, 0, 90]) linear_extrude(4.4)
        polygon([[-w/2, -h/2], [w/2, -h/2], [w/2, h/2-4.5], [w/2-4.5, h/2], [-w/2+4.5, h/2], [-w/2, h/2-4.5]]);
}

module base() difference() {
    union() {
        slab(0, floor_t) difference() { outline(); floor_vents(); }
        slab(floor_t-0.01, z_split) base_outline();
        rear_channel();
        slab(floor_t-0.01, rib_z) rib_lines();
        slab(floor_t-0.01, z_panel) at_all(long_holes) circle(post_r);
        slab(floor_t-0.01, z_main-1) at_all(long_holes) circle(recess_d/2+1.6);
        slab(floor_t-0.01, z_panel-post_gap) intersection() {
            outline(wall/2);
            union() {
                at_all(corner_posts) circle(post_r);
                at_all(pad_mids) circle(mid_post_r);
                at_all(sub_posts) circle(sub_post_r);
            }
        }
        slab(floor_t-0.01, z_main) at_all(main_mounts) translate([0, -main_dy]) circle(boss_r);
    }
    slab(z_main-main_insert_depth, z_main+1) at_all(main_mounts) translate([0, -main_dy]) circle(d = insert_d);
    slab(-1, z_panel+1) at_all(long_holes) circle(d = screw_bore);
    slab(-1, recess_h) at_all(long_holes) circle(d = recess_d);
    translate([0, 0, recess_h]) at_all(long_holes) bridged_seat(recess_d, screw_bore);
    // room for the heads of the screws that hold the board to the top
    slab(z_panel-screw_head_h-0.8, z_panel+1) at_all(short_holes) circle(screw_head_d/2+0.75);
    sd_opening();
    side_slots(-margin, [6:6:24], 9, 25);
    side_slots(-margin, [54:6:66], 9, 25);
    side_slots(panel_size[0]+margin, [6:6:66], 9, 25);
}

module base_print() base();
base_print();
