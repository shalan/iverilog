# OpenSTA helper: list the timing arcs that write_sdf cannot tell apart.
#
# OpenSTA writes one IOPATH per timing arc set. A cell such as an XOR has a
# positive-unate and a negative-unate arc set between the same two pins, and
# unless the liberty gives them an sdf_cond both come out as plain
# "(IOPATH A X ...)" entries, so a simulator keeps only the last one. The
# disable arc of a tristate cell is not written at all.
#
# Usage, after the design is linked and constrained:
#
#     source sta_arc_senses.tcl
#     write_sdf -divider / design.sdf
#     write_arc_senses design.arcs
#
# and then:  sdf_split_arcs.py design.sdf design.arcs <cell models>.v -o fixed.sdf
#
# Each output line is
#     <instance> <from port> <to port> <role> <sense> <rise min> <rise max> <fall min> <fall max>
# with the delays in seconds. For a tristate disable arc "rise" is 0->Z and
# "fall" is 1->Z, for an enable arc Z->1 and Z->0.
#
# Distributed under the terms of the GNU General Public License, version 2
# or later, like the rest of this source tree (see COPYING).

# get_property gives delays in the units of the user interface.
proc arc_seconds { edge property } {
  return [format %.6e [sta::time_ui_sta [get_property $edge $property]]]
}

proc write_arc_senses { filename } {
  set out [open $filename w]
  puts $out "# arc senses written by sta_arc_senses.tcl"
  set written 0
  foreach inst [get_cells -hierarchical *] {
    set inst_name [get_property $inst full_name]
    foreach pin [get_pins -of_objects $inst] {
      if { [get_property $pin direction] == "output" } { continue }
      set edges [get_timing_edges -from $pin]
      if { [llength $edges] < 2 } { continue }
      # group the edges of this pin by the pin they end on
      set groups [dict create]
      foreach edge $edges {
        set to [get_property $edge to_pin]
        if { [get_property [$to instance] full_name] != $inst_name } { continue }
        dict lappend groups [get_property $to lib_pin_name] $edge
      }
      dict for {to_port group} $groups {
        if { [llength $group] < 2 } { continue }
        foreach edge $group {
          # full_name is "<from> -> <to> <role words>"
          set role [join [lrange [get_property $edge full_name] 3 end] _]
          # timing checks are edges too, and write_sdf handles them
          if { [regexp {setup|hold|recovery|removal|width|period|skew|nochange} $role] } { continue }
          puts $out [format "%s %s %s %s %s %s %s %s %s" \
                       $inst_name [get_property $pin lib_pin_name] $to_port \
                       $role [get_property $edge sense] \
                       [arc_seconds $edge delay_min_rise] \
                       [arc_seconds $edge delay_max_rise] \
                       [arc_seconds $edge delay_min_fall] \
                       [arc_seconds $edge delay_max_fall]]
          incr written
        }
      }
    }
  }
  close $out
  puts "write_arc_senses: $written arcs written to $filename"
}
