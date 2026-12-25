// Dimensions and helpers shared by every printed part. Millimetres.
// Assembly frame: x to the right, Y = -y of the board (rear is +Y), z = 0 under the base.
include <params.scad>

$fn = 48;                      // overridden on the command line

// ---- Vertical stack ------------------------------------------------------
floor_t = 2.4;
main_gap = 3.6;                // under the main board: air, solder tails, inserts
z_main = floor_t + main_gap;   // main board underside
z_main_top = z_main + main_t;
z_top = 36;                    // top surface; the feet add their own height below z = 0
plate_t = 2.4;
plate_gap = 8;                 // panel board top to plate underside
z_plate = z_top - plate_t;
z_panel_top = z_plate - plate_gap;
z_panel = z_panel_top - panel_t;   // panel board underside

// ---- Shell ---------------------------------------------------------------
wall = 2.4;
margin = 4;                    // panel board edge to outer face
gap = 0.3;                     // every moving part
z_split = z_panel_top + 3.6;   // where the top meets the base
tongue_t = 1.8;
tongue_h = 3;
fit = 0.2;                     // fixed parts that slide together
main_dy = -1.2;                // main board rear edge relative to the panel board's

// ---- Screws: M3 button heads (ISO 7380), heat-set inserts in 4.0 mm holes ----
insert_d = 4.0;
insert_depth = 7;              // in the top, for M3 x 5.7 inserts
main_insert_depth = 4.8;       // in the base, for M3 x 4 inserts
boss_r = insert_d/2 + 1.6;
screw_bore = 3.4;
screw_head_d = 5.7;
screw_head_h = 1.65;
recess_d = 6.4;
long_screw = 30;               // M3 x 30, from below through a base post
recess_h = 2.0;                // depth of its head in the base
short_screw = 8;               // M3 x 8, panel board to top
main_screw = 6;                // M3 x 6, main board to base
post_r = 3.5;                  // posts under pad corners and around long screws
mid_post_r = 2.5;              // posts half way along pad sides
sub_post_r = 3;                // posts under the sub pad, through the main board
post_gap = 0.05;               // free posts stop this far below the board

// ---- Pads ------------------------------------------------------------------
pad_w = 27;      sub_w = 22;       // visible face
pad_r = 5;       sub_r = 4;
pad_pitch = 30;
sub_post_offset = 13.5;             // from the sub pad centre
electrode_w = 24; sub_electrode_w = 19;
velostat_t = 0.1;                  // measure before printing
velostat_hole = 8;
pad_rest_gap = 0.3;                // plunger to Velostat, no preload
pad_proud = 2.0;                   // above the top surface
flange_t = 2;                      // tabs under the plate
flange_out = 1.2;
// Spring legs, see pad.scad. tools/tests/test_pad_spring.py calculates their force.
leg_t = 0.65;                      // thickness of the 45 degree strips
leg_w = 1.5;                       // from the pad's centre outwards
leg_a = 0.9;                       // middle of the leg to the ends of its strips
leg_top = plate_gap - gap - flange_t;
foot_t = 0.6;
foot_w = 3.4;
foot_r = 13.85;  sub_foot_r = 11.35;  // from the pad's centre; the board keeps 13.0-14.7 and 10.5-12.2 free

// ---- Buttons ----------------------------------------------------------------
cap_w = 10;
cap_r = 2.5;
cap_proud = 1.6;
cap_travel = 0.3;
collar_t = 1.2;
collar_bottom = 5.9;               // above the panel board
tab_out = 1.1;                     // retaining tabs beyond the cap
tab_t = 1.2;

// ---- Knobs, from the Alps drawings --------------------------------------------
shaft_d = 6; shaft_flat = 4.5;
pot_collar_h = 11.8;  pot_flat_l = 7;
enc_collar_h = 11.5;  enc_flat_l = 10;  enc_travel = 0.5;
collar_d = 7;                      // measure before printing
shaft_hole = collar_d+1;
knob_d = 15;

// ---- Screen module, LCD wiki MSP3222 drawing V1.0. Positions along x are from the end
// without the header, which is on the left when the angle in mechanical.json is 0. Measure yours before printing.
screen_module = [90.5, 55.04];
screen_holes = [84.5, 49.04];      // centred, 3.2 mm
screen_glass = [77.7, 55.04];
screen_glass_x0 = 6.39;
screen_lit = [64.8, 48.6];
screen_lit_x0 = 9.89;
screen_header_x = 90.5-2;          // pin row
screen_standoff = 2.54;            // the header's plastic; spacers of the same height
screen_pcb_t = 1.6;
screen_margin = 1;                 // visible border around the lit area
screen_rim_gap = 0.4;

// ---- Rear plate: held by lips of the base, outside its rim ----
lip = 1.2;                         // depth of the lips
rear_rim = 1.9;                    // the rim around the plate's visible face

// ---- Rear connectors above the main board: see README for sources --------------------
jack635_axis = 6.5;  jack635_hole = 11.2;  jack635_body = [9.32, 6.43];  // -x, +x of the axis
jack635_depth = 24.3; jack635_nose = 8.9;
// Same Sky SJ1-3535NG. Jack heights come from mechanical.json, as the tallest the drawings allow.
trs35_axis = 7.0;
trs35_body = [4.9, 3.3];           // -x, +x of the axis, seen from above with the rear edge away
trs35_depth = 14;
trs35_nose = 6;  trs35_nose_l = 4; // diameter, length beyond the body
trs35_setback = 0.8;               // body behind the board edge
trs35_hole = trs35_nose+0.6;
trs35_reach = 3.2;                 // nose beyond the board edge: trs35_nose_l-trs35_setback
assert(abs(trs35_nose_l-trs35_setback-trs35_reach) < 0.001);
usb_c_axis = 1.7;                  // measure before printing
usb_plug = [12.35, 6.5];           // shell of the cable's plug; measure before printing
usb_c_open = [usb_plug[0]+0.8, usb_plug[1]+0.8];
power_axis = 5.5;    power_body = [13.8, 6.5, 8.5];                     // E-Switch EG1224 drawing
power_lever = [5, 4, 9];           // width, height, tip to body
power_travel = 4;
power_open = [power_lever[0]+power_travel+1, power_lever[1]+1];
sd_window = [18, 11];

assert(trs35_reach >= margin+main_dy, "3.5 mm plugs would meet the rear plate: move the jacks outwards");
assert(screen_h < plate_gap-0.5, "the screen would touch the plate");
assert(z_panel_top + insert_depth < z_top - 2, "insert hole too close to the top face");
assert(recess_h + long_screw > z_panel_top + 4 && recess_h + long_screw < z_panel_top + insert_depth,
       "long screw does not fit its insert");

// ---- Status LED D33: a light hole in the plate, above its place on the panel board ----
status_led = [143.6, 77.4];
status_hole = 1.5;

// ---- Catches at the rear left: a rib of the rear plate in a window of the top's tongue ----
latch_w = 10;                      // window; its roof in printing is a bridge
latch_play = 0.2;                  // all round the rib, except where it passes through
latch_lead = 0.4;                  // 45 degree chamfer of the rib tip
latch_drop = 0.5;                  // play under the rib: sag of the window's bridge and print errors
latch_rib_h = 0.9;
latch_foot = z_split-3.3;          // the tongue is this deep around a window
latch_z0 = z_split-2;              // window
latch_z1 = z_split-0.4;
assert(latch_foot > z_panel_top+0.2, "the catches would touch the panel board");

// ---- Derived positions ------------------------------------------------------------------
all_pads = concat(pads, [sub_pad]);
// Holes near the board edge hold the board to the top; the rest take the long screws.
hook_x = [10, 45, 78]; hook_w = 12;     // catches, each in a tab this wide
function near_edge(h) = min(h[0], h[1], panel_size[0]-h[0], panel_size[1]-h[1]) < 4;
short_holes = [for (h = panel_holes) if (near_edge(h)) h];
long_holes = [for (h = panel_holes) if (!near_edge(h)) h];
main_mounts = [for (h = main_holes) if (h[2] < 5) h];

function dist(a, b) = norm([a[0]-b[0], a[1]-b[1]]);
function unique(v) = [for (i = [0:len(v)-1])
    if (len([for (j = [0:1:i-1]) if (dist(v[i], v[j]) < 0.5) 1]) == 0) v[i]];
function not_at(v, w) = [for (p = v) if (len([for (q = w) if (dist(p, q) < 0.5) 1]) == 0) p];

h_pitch = pad_pitch/2;
pad_corners = unique([for (p = pads, i = [-1, 1], j = [-1, 1]) [p[0]+i*h_pitch, p[1]+j*h_pitch]]);
pad_mids = unique([for (p = pads, d = [[1,0],[-1,0],[0,1],[0,-1]]) [p[0]+d[0]*h_pitch, p[1]+d[1]*h_pitch]]);
sub_corners = [for (i = [-1, 1], j = [-1, 1]) [sub_pad[0]+i*sub_post_offset, sub_pad[1]+j*sub_post_offset]];
corner_posts = not_at(pad_corners, long_holes);
sub_posts = not_at(sub_corners, long_holes);
// Corners shared by several pads: the top reaches down to the board here too.
inner_corners = [for (c = pad_corners)
    if (len([for (p = pads) if (dist(p, c) < pad_pitch*0.75) 1]) >= 2
        && c[1] > min([for (q = pad_corners) q[1]]) + 1 && c[1] < max([for (q = pad_corners) q[1]]) - 1
        && c[0] > min([for (q = pad_corners) q[0]]) + 1) c];

// Centre of a part of the screen, as an offset from the module's centre before turning.
function screen_dx(x0, w) = x0 + w/2 - screen_module[0]/2;
lit_dx = screen_dx(screen_lit_x0, screen_lit[0]);
glass_dx = screen_dx(screen_glass_x0, screen_glass[0]);

// ---- Helpers -----------------------------------------------------------------------------------
module at(p) translate([p[0], -p[1]]) children();
module at_all(v) for (p = v) at(p) children();
// The same facets everywhere, so that gaps between rounded parts stay even.
module rounded(w, h, r) offset(r, $fn = 32) square([w-2*r, h-2*r], center = true);
module slab(z0, z1) translate([0, 0, z0]) linear_extrude(z1-z0, convexity = 20) children();

module on_screen() at(screen) rotate(screen[2]) children();   // header end at +x
// Case outline, moved inwards by d. The rear corners are nearly square for the rear plate.
module outline(d = 0) {
    x0 = -margin; x1 = panel_size[0]+margin; y0 = -panel_size[1]-margin; y1 = margin;
    offset(delta = -d) hull() {
        for (x = [x0+margin, x1-margin]) translate([x, y0+margin]) circle(margin);
        for (x = [x0+1.5, x1-1.5]) translate([x, y1-1.5]) circle(1.5);
    }
}
module label(s, size = 2.8, halign = "center")   // size is the capital height
    text(s, size = size, font = "Liberation Sans:style=Bold", halign = halign, valign = "center", $fn = 8);

// A slope under a tab that hangs below a corner: 45 degrees, clear of the corner by the gap.
// Polygon in (outwards, up). The corner is at [r, z]; the tab reaches from r0 to r1, down to z0.
// flat: how much of its top may stay level, gap below z.
module tab_profile(r0, r1, z0, r, z, flat = 0) {
    top = z-gap;
    sum = r+z-gap*sqrt(2);                       // the slope is the line outwards + up = sum
    if (flat > 0) polygon([[r0-1, z0], [r1, z0], [r1, top-(r1-r0-flat)], [r0+flat, top], [r0-1, top]]);
    else polygon([[r0-1, z0], [r1, z0], [r1, sum-r1], [r0, sum-r0], [r0-1, sum-r0]]);
}
// Extrudes such a profile w wide along a side at angle a.
module along_side(a, w) rotate(a) translate([0, w/2, 0]) rotate([90, 0, 0]) linear_extrude(w) children();

// Seat of a screw head printed over its recess: each layer is bridged from side to side.
// d, w: recess and hole. The seat is at z = 0; subtract this above it.
bridge_t = 0.4;
module bridged_seat(d, w) {
    slab(-0.01, bridge_t) intersection() { circle(d = d); square([w, d], center = true); }
    slab(0, 2*bridge_t) square(w, center = true);
}
