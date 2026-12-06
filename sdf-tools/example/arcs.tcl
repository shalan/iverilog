# sta -no_splash -exit arcs.tcl      (R = <pdk>/sky130A/libs.ref/sky130_fd_sc_hd)
# LIB names another liberty file, such as one written by lib_add_sdf_cond.py
if { [info exists ::env(LIB)] } {
  read_liberty $::env(LIB)
} else {
  read_liberty $::env(R)/lib/sky130_fd_sc_hd__tt_025C_1v80.lib
}
read_verilog arcs.v
link_design arcs
set_input_transition 0.2 [all_inputs]
set_load 0.02 [all_outputs]
source ../sta_arc_senses.tcl
write_sdf -divider / arcs.sdf
write_arc_senses arcs.arcs
exit
