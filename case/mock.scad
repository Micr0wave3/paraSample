// Stand-ins for everything that is not printed. Used by assembly.scad and by the collision test.
// Sizes marked M are assumptions: measure before printing. Sources are in README.md.
include <common.scad>

part = "all";

velostat_margin = 0.5;
switch_body_h = 3.45;
switch_plunger_d = 3.5;
pot_body = [9.8, 12.1, 6.8];
enc_body = [11.7, 13.5, 4.5];
ribbon = [25.5, 6.3, 16.1];        // M: 2 x 8 IDC socket with strain relief on its upright header
ribbon_flat = 14;                  // M: the same socket in front of the main board's right-angle header
screen_screw = 8;                  // M3 x 8 through washer, module, spacer, board and nut
screen_washer = 0.5;
screen_spacer = 2.5;
screen_nut_h = max(1.8, screen_screw-screen_washer-screen_pcb_t-screen_spacer-panel_t);   // thin nut or screw end
screen_tail = 2;                   // header pins, cut to this after soldering
usb_c_body = [8.94, 7.35, 3.3];
usb_c_reach = 0;                   // shell beyond the board edge, as KiCad's footprint has it
jack635_nut = [14.5, 2.5];         // M
jack635_plug_d = 14.5;
trs35_plug_d = 10.5;
sd_body = [15.7, 14];
sd_card = [11, 0.8, 1.5];          // width, thickness, M: part outside the slot
$fn = 24;

module box(size, z = 0) translate([-size[0]/2, -size[1]/2, z]) cube(size);
module d_shaft(h0, h1, flat_l) {
    slab(h0, h1-flat_l) circle(d = shaft_d);
    slab(h1-flat_l-0.01, h1) intersection() {
        circle(d = shaft_d);
        translate([-5, -10+shaft_flat-shaft_d/2]) square([10, 10]);
    }
}
module others(list, t) for (o = list) at([o[1], o[2]])
    box([o[5], o[6], max(o[4], 0.1)], o[3] == "bottom" ? -t-o[4] : 0);

// ---- Panel board, z = 0 on its top side ----
module bare_panel() slab(-panel_t, 0) difference() {
    translate([0, -panel_size[1]]) square(panel_size);
    at_all(panel_holes) circle(d = 3.2);
}
module sheets(t = velostat_t) for (p = all_pads)
    let (w = (p == sub_pad ? sub_electrode_w : electrode_w)+2*velostat_margin)
        slab(-0.01, t) at(p) difference() { rounded(w, w, 2); circle(d = velostat_hole); }
module leds() {
    at_all(pad_leds) box([3.7, 3.5, pad_led_h]);
    at_all(button_leds) box([2.2, 2, button_led_h]);
}
module switches() at_all(buttons) { box([6, 6, switch_body_h]); box([9, 5.2, 0.6]); }
module electrodes() for (p = all_pads) let (w = p == sub_pad ? sub_electrode_w : electrode_w)
    slab(-0.3, 0) at(p) difference() { square(w, center = true); circle(d = 7); }   // drawn thicker
module panel_board() {
    bare_panel(); sheets(); leds(); switches();
    for (p = pots) at(p) rotate(p[2]-90) {          // terminals 7.5 mm in front of the shaft
        translate([0, -0.5, 0]) box(pot_body);
        slab(0, pot_collar_h) circle(d = collar_d);
        rotate(180) d_shaft(pot_collar_h-0.01, pot_h, pot_flat_l);
        translate([-3.5, -8.5, 0]) cube([7, 3, 2]);
        translate([-6, -8.5, -panel_t-2.2]) cube([12, 14.5, 2.2]);
    }
    at(encoder) {
        for (s = [0, 1]) mirror([0, s, 0]) {         // terminals in front, switch contacts behind
            translate([-3.5, -8.5, 0]) cube([7, 3, 2]);
            translate([-3.5, -8.5, -panel_t-2]) cube([7, 3, 2]);
        }
        box(enc_body); slab(0, enc_collar_h) circle(d = collar_d);
        box([14, 14, 2], -panel_t-2);
    }
    on_screen() {
        box([screen_module[0], screen_module[1], screen_pcb_t], screen_standoff);
        translate([glass_dx, 0, 0]) box([screen_glass[0], screen_glass[1], screen_h-screen_standoff-1], screen_standoff+1);
        translate([screen_header_x-screen_module[0]/2, 0, 0]) {
            box([2.5, 35.6, screen_standoff+0.1]); box([1.6, 33.7, screen_tail], -panel_t-screen_tail);
        }
        for (x = [-1, 1], y = [-1, 1]) translate([x*screen_holes[0]/2, y*screen_holes[1]/2]) {
            slab(0, screen_standoff+0.1) circle(d = 5.5);
            slab(screen_standoff+screen_pcb_t-0.1, screen_standoff+screen_pcb_t+screen_washer+screw_head_h) circle(d = 6);
            slab(-panel_t-screen_nut_h, -panel_t+0.1) circle(d = 6.4);
        }
    }
    at(panel_j1) rotate(90-panel_j1[2]) {
        box([ribbon[0], ribbon[1], ribbon[2]], -panel_t-ribbon[2]); box([20.3, 5, 2]);
    }
    others(panel_other, panel_t);
}
module actuators() at_all(buttons) slab(switch_body_h-0.01, switch_h) circle(d = switch_plunger_d);
module encoder_shaft() at(encoder) rotate(180) d_shaft(enc_collar_h+0.55, encoder_h, enc_flat_l);

// ---- Main board: y = 0 at its rear edge, z = 0 on its top side ----
module toward_rear(y, z) translate([0, -y, z]) rotate([-90, 0, 0]) children();   // extrudes to the rear
module jack635(h) {
    d = -(margin-wall)-main_dy;                     // body face touches the rear plate
    translate([-jack635_body[0], -d-jack635_depth, 0]) cube([jack635_body[0]+jack635_body[1], jack635_depth, h]);
    toward_rear(d, jack635_axis) cylinder(d = 10.6, h = jack635_nose);
    toward_rear(d-wall, jack635_axis) cylinder(d = jack635_nut[0], h = jack635_nut[1]);
}
module trs35(h) {
    translate([-trs35_body[0], -trs35_setback-trs35_depth, 0])
        cube([trs35_body[0]+trs35_body[1], trs35_depth, h]);
    toward_rear(trs35_setback+0.01, trs35_axis) cylinder(d = trs35_nose, h = trs35_nose_l+0.01);
}
module usb_c() translate([0, usb_c_reach-usb_c_body[1]/2, 0]) box(usb_c_body);
module power(y) translate([0, -y, 0]) {                 // y: middle of the body; the lever at both ends
    box(power_body);
    translate([0, (power_body[1]+power_lever[2])/2-0.01, power_axis-power_lever[1]/2])
        box([power_lever[0]+power_travel, power_lever[2], power_lever[1]]);
    box([10, 5, 1.9], -main_t-1.9);
}
module main_board() {
    slab(-main_t, 0) difference() {
        translate([0, -main_size[1]]) square(main_size);
        for (h = main_holes) at(h) circle(d = h[2]);
    }
    for (p = rear_parts) at([p[1], 0]) {
        if (p[2] == "jack635") jack635(p[4]);
        if (p[2] == "trs35") trs35(p[4]);
        if (p[2] == "usb_c") usb_c();
        if (p[2] == "power") power(p[5]);
    }
    at([sd_body[0]/2, sd_y]) box([sd_body[0], sd_body[1], sd_h]);
    at([0, sd_y]) translate([2.5-sd_card[2], 0, 0]) box([5, sd_card[0], sd_card[1]], 0.5);
    at([main_j1[0], main_size[1]]) {                // right-angle header, socket in front of the board
        translate([0, 4, 0]) box([20.3, 8, 5.1]);
        translate([0, -ribbon_flat/2-0.1, 0]) box([ribbon[0], ribbon_flat, ribbon[1]], 2.54-ribbon[1]/2);
    }
    others(main_other, main_t);
}
module plugs() for (p = rear_parts) at([p[1], 0]) {
    if (p[2] == "jack635") toward_rear(-(margin-wall)-main_dy-jack635_nose-0.1, jack635_axis) cylinder(d = jack635_plug_d, h = 35);
    if (p[2] == "trs35") toward_rear(-trs35_reach-0.1, trs35_axis) cylinder(d = trs35_plug_d, h = 25);
    if (p[2] == "usb_c") toward_rear(-usb_c_reach-0.1, usb_c_axis) linear_extrude(25)
        rounded(usb_plug[0], usb_plug[1], 3);
}

// ---- Screws and the space a screwdriver needs, assembly frame ----
module screw(z, up, l) translate([0, 0, z]) mirror([0, 0, up ? 0 : 1]) {   // z = seat of the head
    slab(-screw_head_h, 0) circle(d = screw_head_d);
    slab(-0.01, l) circle(d = 3);
}
module screws_panel() at_all(short_holes) screw(z_panel, true, short_screw);
module screws() {
    at_all(long_holes) screw(recess_h, true, long_screw);
    screws_panel();
    at_all(main_mounts) translate([0, -main_dy, 0]) screw(z_main_top, false, main_screw);
}
driver_d = 6;
module drivers_main() at_all(main_mounts) translate([0, -main_dy]) slab(z_main_top+screw_head_h, 90) circle(d = driver_d);
module drivers_panel() at_all(short_holes) slab(-30, z_panel-screw_head_h) circle(d = driver_d);
module drivers_case() at_all(long_holes) slab(-40, recess_h-screw_head_h) circle(d = driver_d);

module on_panel() translate([0, 0, z_panel_top]) children();
module on_main() translate([0, -main_dy, z_main_top]) children();

if (part == "panel_board") on_panel() panel_board();
if (part == "bare_panel") on_panel() bare_panel();
if (part == "sheets_thick") on_panel() sheets(0.25);           // for the section pictures only
if (part == "leds") on_panel() leds();
if (part == "switches") on_panel() switches();
if (part == "electrodes") on_panel() electrodes();
if (part == "actuators") on_panel() actuators();
if (part == "encoder_shaft") on_panel() encoder_shaft();
if (part == "main_board") on_main() main_board();
if (part == "plugs") on_main() plugs();
if (part == "screws") screws();
if (part == "screws_panel") screws_panel();
if (part == "drivers_main") drivers_main();
if (part == "drivers_panel") drivers_panel();
if (part == "drivers_case") drivers_case();
