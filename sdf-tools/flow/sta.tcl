# OpenSTA part of the flow. The Makefile passes everything in FLOW_*
# environment variables. With FLOW_SDF set it writes the SDF file and the
# arc list for sdf_split_arcs.py; without it, it reports the timing.

proc flow_env { name } {
  if { [info exists ::env($name)] } { return $::env($name) }
  return ""
}

read_liberty $::env(FLOW_LIB)
read_verilog $::env(FLOW_NETLIST)
link_design $::env(FLOW_TOP)

if { [flow_env FLOW_SDC] ne "" } {
  read_sdc $::env(FLOW_SDC)
} else {
  if { [llength [get_ports -quiet $::env(FLOW_CLOCK)]] == 0 } {
    puts "Error: $::env(FLOW_TOP) has no port $::env(FLOW_CLOCK); set CLOCK or SDC"
    exit 1
  }
  create_clock -name $::env(FLOW_CLOCK) -period $::env(FLOW_PERIOD) \
      [get_ports $::env(FLOW_CLOCK)]
}

if { [flow_env FLOW_SDF] ne "" } {
  source [file join $::env(FLOW_TOOLS) sta_arc_senses.tcl]
  write_sdf -divider / $::env(FLOW_SDF)
  write_arc_senses $::env(FLOW_ARCS)
} else {
  report_checks -path_delay max -format summary
  report_checks -path_delay min -format summary
  report_wns
  report_tns
}
exit
