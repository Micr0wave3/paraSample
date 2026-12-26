// Side view for docs/build-guide.md: the screen's header pins above the MIC/GTR jack, seen from the
// right side of the case. A flat drawing from the model's dimensions; rear to the left.
// openscad --preview --projection o --camera 26,19,0,0,0,0,118 --imgsize 2400,1500
//          --colorscheme Tomorrow -o out.png case/header_view.scad      (then halve the picture)
include <common.scad>

tail_cut = 2;                                  // trim the pins to this
tail_long = 4.2;                               // as soldered
jack = [for (p = rear_parts) if (p[3] == "MIC/GTR") p][0];
jack_y0 = main_dy + (-(margin-wall)-main_dy);  // body face, panel board's y
jack_top = z_main_top + jack[4];
pin_y0 = screen[1] - 16.85;  pin_l = 33.7;     // the header row, as mock.scad draws it
header_top = z_panel_top + screen_standoff;

module bar(y0, y1, z0, z1, c) color(c) translate([y0, z0]) square([y1-y0, z1-z0]);
module note(y, z, s, c = "#202020", halign = "left") color(c) translate([y, z, 1])
    text(s, size = 1.25, font = "Liberation Sans:style=Bold", halign = halign, valign = "center");

bar(-3, 55, z_plate, z_top, "#39444f");                                   // top plate
bar(5, 53, header_top, header_top+screen_pcb_t, "#8a2e2e");               // screen's board
bar(9, 52, header_top+screen_pcb_t, z_panel_top+screen_h, "#101418");     // glass
bar(pin_y0-0.9, pin_y0+pin_l+0.9, z_panel_top, header_top, "#202020");    // header plastic
bar(-3, 55, z_panel, z_panel_top, "#2f7d4f");                             // panel board
for (i = [0:13]) {
    y = pin_y0 + 0.33 + i*2.54;
    bar(y-0.32, y+0.32, z_panel-tail_cut, z_panel, "#c9a227");
    bar(y-0.32, y+0.32, z_panel-tail_long, z_panel-tail_cut-0.15, "#e02020");
}
bar(jack_y0, jack_y0+24.3, z_main_top, jack_top, "#2a5d9f");              // jack body
bar(-3, 55, z_main, z_main_top, "#1d4570");                               // main board

note(27, z_plate+1.2, "top of the case", "#ffffff", "center");
note(27, header_top+0.8, "screen module", "#ffffff", "center");
note(-2.5, z_panel+0.8, "panel board", "#ffffff");
note(25, 17.5, "gold: pins cut to 2.0 mm", "#705a00");
note(25, 15.3, "red: cut this off (4.2 mm as soldered)", "#e02020");
note(10, 15, "MIC/GTR jack, up to 12.9 high", "#ffffff", "center");
note(27, z_main+0.8, "main board", "#ffffff", "center");
note(25, 13.1, str("panel board to jack: ", round((z_panel-jack_top)*10)/10, " mm"));
