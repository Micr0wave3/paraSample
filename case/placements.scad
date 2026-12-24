// Where every printed part sits: [part, name, translation, rotation about x, what moves it].
// The STLs are in printing position; p_assembly = translation + rotate_x(rotation) * p_stl.
include <common.scad>

pad_face = z_top + pad_proud;
cap_face = z_top + cap_proud;

function flipped(part, name, p, z, moves) = [part, name, [p[0], -p[1], z], 180, moves];
placements = concat(
    [["base", "base", [0, 0, 0], 0, "fixed"],
     ["rear", "rear", [0, margin, 0], 90, "fixed"],
     ["top", "top", [0, 0, z_top], 180, "fixed"]],
    [for (i = [0:len(pads)-1]) flipped("pad", str("PAD", i+1), pads[i], pad_face, "pad")],
    [flipped("pad_sub", "PAD17", sub_pad, pad_face, "pad")],
    [for (i = [0:len(buttons)-1]) flipped("cap", str("SW", i+1), buttons[i], cap_face, "cap")],
    [for (i = [0:len(buttons)-1]) ["lightguide", str("SW", i+1),
        [buttons[i][0], -buttons[i][1]+3.4, z_panel_top], -90, "cap"]],
    [for (i = [0:len(pots)-1]) flipped("knob_pot", str("RV", i+1), pots[i], z_panel_top+pot_h+2.3, "fixed")],
    [flipped("knob_encoder", "ENC1", encoder, z_panel_top+encoder_h+2.3, "encoder")]);

echo(placements = placements);
echo(facts = [["z_panel", z_panel], ["z_panel_top", z_panel_top], ["z_plate", z_plate], ["z_top", z_top],
    ["floor_t", floor_t], ["gap", gap], ["pad_rest_gap", pad_rest_gap], ["cap_travel", cap_travel],
    ["enc_travel", enc_travel], ["cap_w", cap_w], ["pad_w", pad_w], ["sub_w", sub_w],
    ["electrode_w", electrode_w], ["sub_electrode_w", sub_electrode_w],
    ["shaft_hole", shaft_hole], ["wall", wall], ["z_main", z_main], ["z_main_top", z_main_top], ["tab_out", tab_out], ["velostat_t", velostat_t],
    ["leg_t", leg_t], ["leg_w", leg_w], ["leg_a", leg_a], ["leg_top", leg_top], ["foot_t", foot_t],
    ["foot_r", foot_r], ["sub_foot_r", sub_foot_r]]);
function on_board(dx) = screen[0] + cos(screen[2])*dx;     // for a point on the module's centre line
echo(screen_header = on_board(screen_header_x-screen_module[0]/2));
echo(screen_lit = [on_board(lit_dx), screen[1], screen_lit[0], screen_lit[1]]);
