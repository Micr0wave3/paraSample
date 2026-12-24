// The whole instrument, from the built STLs and the stand-ins in mock.scad.
// mode: "closed", "exploded", "section_pad" (cut along the third pad row) or
// "section_button" (cut along the middle button column). tools/render_case.py lays the coloured
// cross-sections over the cut, because the preview draws every cut face in the same grey.
include <placements.scad>
use <mock.scad>
use <top.scad>

mode = "closed";
stl = "stl/";                      // folder of the built parts
$fn = 32;

explode = mode == "exploded" ? 1 : 0;
section = mode == "section_pad" || mode == "section_button";

function lift(part) = explode * (
    part == "base" ? 0 : part == "rear" ? 0 : part == "top" ? 150 :
    part == "pad" || part == "pad_sub" ? 118 : part == "cap" || part == "lightguide" ? 118 : 178);
rear_shift = explode*45;
colours = [["base", "#a9b8c6"], ["rear", "#d98a3d"], ["top", "#39444f"], ["pad", "#f2ead8"],
           ["pad_sub", "#f2ead8"], ["cap", "#b9c4cc"], ["lightguide", "#35b6e6"],
           ["knob_pot", "#e2573b"], ["knob_encoder", "#e8b23a"]];
function colour(part) = [for (c = colours) if (c[0] == part) c[1]][0];

module printed(p) cut(colour(p[0]))
    translate(p[2] + [0, p[0] == "rear" ? rear_shift : 0, lift(p[0])]) rotate([p[3], 0, 0])
        import(str(stl, p[0], ".stl"), convexity = 20);

// Colours a part and, in the section modes, cuts it. Each part is cut on its own because the
// preview cannot cut the whole assembly at once.
module cut(c) color(c) if (section) intersection() { children(); half_space(); } else children();
module half_space() {
    big = 600;
    if (mode == "section_pad") translate([-big/2, -pads[8][1], -big/2]) cube(big);
    else translate([buttons[1][0]-big, -big/2, -big/2]) cube(big);
}

module paint() cut("white") slab(z_top-0.6, z_top-0.15) labels();
// Something to show on the screen: a waveform.
module wave() for (i = [-30:30]) translate([i, 0])
    square([0.6, 3+28*abs(sin(i*23)*cos(i*7))*(1-abs(i)/34)], center = true);
module screen_face(z) translate([0, 0, z_panel_top+screen_h+z]) linear_extrude(0.05) on_screen() children();

for (p = placements) printed(p);
translate([0, 0, lift("top")]) paint();
translate([0, 0, lift("knob_pot")+z_panel_top+pot_h+2.3]) cut("white")          // pointers
    at_all(pots) translate([0, 0, -0.75]) linear_extrude(0.7) translate([-0.6, knob_d/2-4.9]) square([1.2, 4]);
translate([0, 0, 75*explode]) {
    cut("#2f7d4f") on_panel() panel_board();
    cut("#222222") on_panel() { actuators(); encoder_shaft(); }
    cut("#101418") screen_face(0) translate([glass_dx, 0]) square(screen_glass, center = true);
    cut("#1c2f4a") screen_face(0.05) translate([lit_dx, 0]) square(screen_lit, center = true);
    cut("#8fe3ff") screen_face(0.1) translate([lit_dx, 0]) wave();
    cut("#ff5ab0") on_panel() at_all(concat(pad_leds, button_leds)) slab(0.5, 1.95) square(1.6, center = true);
}
translate([0, rear_shift, 32*explode]) cut("#2a5d9f") on_main() main_board();
if (!explode) cut("#8a8a8a") screws();
