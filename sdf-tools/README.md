# SDF tools for OpenSTA files

Two small scripts that make an SDF file written by OpenSTA usable for
gate-level simulation of cells that have more than one timing arc between
the same two pins.

## The problem

An XOR has two arcs from `A` to `X`: with `B` low the output follows `A`,
with `B` high it is inverted, and the two have different delays. Where the
liberty file gives such arcs without a `when` or `sdf_cond` (as the sky130
libraries do), OpenSTA writes them as two entries with the same pins:

    (IOPATH A X (0.437::0.437) (0.189::0.189))
    (IOPATH A X (0.394::0.394) (0.281::0.281))

A simulator applies the entries in order, so the second replaces the first
on every path from `A` to `X`, and half of the arcs simulate with the delay
of the other half. Nothing in the file says which entry is which, so a
simulator cannot repair this by itself. (`vvp` prints a warning when it
reads such a file.) In `sky130_fd_sc_hd` this affects `xor2`, `xnor2`,
`xor3`, `xnor3`, `ha`, `fa`, `fah`, `fahcin`, `fahcon`, `mux2`, `mux2i` and
`mux4`. OpenSTA also leaves out the disable arc of tristate cells (`ebufn`,
`einvn`, `einvp`), so they turn off with their turn-on delay.

## The fix

1. `sta_arc_senses.tcl`, sourced in the OpenSTA run, writes a list of every
   instance pin pair that has more than one arc: the sense of each arc
   (positive or negative unate) and its delays.

       source sta_arc_senses.tcl
       write_sdf -divider / design.sdf
       write_arc_senses design.arcs

2. `sdf_split_arcs.py` rewrites the SDF file. Each repeated entry is matched
   to its arc by its delay values, not by its position, and replaced by one
   `(COND <condition> (IOPATH ...))` entry per path of that polarity in the
   cell's Verilog model, with the condition taken from the model:

       sdf_split_arcs.py design.sdf design.arcs sky130_fd_sc_hd.v -o fixed.sdf

       (COND B (IOPATH A X (0.437::0.437) (0.189::0.189)))
       (COND !B (IOPATH A X (0.394::0.394) (0.281::0.281)))

   The enable pin of a tristate cell gets the six-value form of the IOPATH,
   with the disable delays (`--keep-tristate` leaves it alone).

The script prints how many pin pairs it found and split. Anything it cannot
resolve is left as it was and listed, and the exit status is then 1.

Simulate with the fixed file as usual:

    iverilog -g2012 -gspecify -ginterconnect -s tb -Tmax -o sim.vvp \
        tb.v netlist.v primitives.v sky130_fd_sc_hd.v
    vvp -n sim.vvp

## Example

`example/` has a netlist with one instance of each kind of affected cell and
a testbench that prints the delay of each arc. With `R` set to the
`sky130_fd_sc_hd` folder of the PDK (`<pdk>/sky130A/libs.ref/sky130_fd_sc_hd`):

    cd example
    R=$R sta -no_splash -exit arcs.tcl
    ../sdf_split_arcs.py arcs.sdf arcs.arcs $R/verilog/sky130_fd_sc_hd.v -o arcs_fixed.sdf
    iverilog -g2012 -gspecify -ginterconnect -s tb -Tmax -DSDFFILE='"arcs_fixed.sdf"' \
        -o arcs.vvp tb.v arcs.v $R/verilog/primitives.v $R/verilog/sky130_fd_sc_hd.v
    vvp -n arcs.vvp

Compile with `-DSDFFILE='"arcs.sdf"'` to see the delays of the original
file. Some of the arcs, in ns:

| arc | OpenSTA | original SDF | fixed SDF |
|---|---|---|---|
| xor2 A rises, B=1 (X falls) | 0.189 | 0.281 | 0.189 |
| xor2 A falls, B=1 (X rises) | 0.437 | 0.394 | 0.437 |
| xnor2 A rises, B=1 (Y rises) | 0.272 | 0.464 | 0.272 |
| fa A falls, B=0 CIN=1 (SUM rises) | 0.700 | 0.570 | 0.700 |
| mux2 S falls, A0=1 A1=0 (X rises) | 0.365 | 0.272 | 0.365 |
| ebufn TE_B rises, A=1 (Z turns off) | 0.021 | 0.251 | 0.021 |

## Notes

- The conditions use `!` and `&`, which `vvp` in this source tree matches
  against the conditions of the specify paths. They are ordinary SDF, but
  the fixed file has not been tried with other simulators.
- The SDF file must be laid out the way OpenSTA writes it, one entry per
  line, and the arc list must come from the same OpenSTA run.
- Tried with OpenSTA 3.1.0 and `sky130_fd_sc_hd` only.
- The scripts need Python 3 and nothing outside its standard library.
