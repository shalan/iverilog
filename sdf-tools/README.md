# SDF tools for OpenSTA files

Scripts that make the SDF files OpenSTA writes usable for gate-level
simulation of cells that have more than one timing arc between the same
two pins.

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
`mux4`: 67 pin pairs in 31 cells. OpenSTA 3.1 also leaves out the disable arc
of tristate cells (`ebufn`, `einvn`, `einvp`), so they turn off with their
turn-on delay. We reported this ([OpenSTA#596][596]), and it is fixed since
11 December 2026: the version after it, 3.2, writes the turn-off delays.

[596]: https://github.com/parallaxsw/OpenSTA/issues/596

There are two ways to fix it. The first is done once per library and is the
one to prefer; the second works on an SDF file that already exists.

## Fix 1: conditions in the liberty file

`lib_add_sdf_cond.py` writes a copy of a liberty file in which each such
arc has a condition. It takes the conditions from the Verilog cell models,
where every conditional path has a polarity (`if (!B) (A +=> X)`,
`if (B) (A -=> X)`): each arc is replaced by one copy per Verilog path of
its polarity, with `when` and `sdf_cond` set and the delay tables unchanged.

    lib_add_sdf_cond.py -v sky130_fd_sc_hd.v -o newlib sky130_fd_sc_hd__tt_025C_1v80.lib

The new file has the name of the old one, in the folder given with `-o`;
the input file is never changed. Several liberty files can be given at
once. With `--parens --sorted --no-comment` the result follows the style of
the sky130 libraries that have these conditions already (`sky130_fd_sc_hs`
and others): conditions as `"(!B)"`, the two attributes in alphabetical
order among the others of the timing group, and no comment line added at
the top of the file. Read the new file in OpenSTA in place of the old one, and `write_sdf`
writes the conditions itself:

    (COND B
     (IOPATH A X (0.437::0.437) (0.189::0.189)))
    (COND !B
     (IOPATH A X (0.394::0.394) (0.281::0.281)))

Because the tables are copied, static timing results do not change. Arcs
that have an `sdf_cond` already are not touched. Pin pairs the script cannot
resolve are left as they were and listed, and the exit status is then 1.
Among them are cells with a specify path the script does not understand,
arcs with several related pins, and arcs with a `when` but no `sdf_cond`.

This does not add the disable delays of tristate cells, which OpenSTA 3.1 does
not write whatever the liberty file says. Use fix 2 on the SDF file for
those; it leaves the entries that already have a condition alone. With OpenSTA
3.2 this step is optional. That version writes

    (IOPATH TE_B Z () () (0.076::0.076) (0.412::0.412) (0.021::0.021) (0.251::0.251))

where the first two values, 0 to 1 and 1 to 0, are empty. The output of such a
cell turns on and off at the right times, but goes to X without a delay when
its enable becomes unknown. The script fills the two values in, and the result
is then the same file from either version.

## Fix 2: rewriting the SDF file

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

   The enable pin of a tristate cell gets the six-value form of the IOPATH
   with the disable delays, all six filled in (`--keep-tristate` leaves it
   alone).

The script prints how many pin pairs it found and split. Anything it cannot
resolve is left as it was and listed, and the exit status is then 1.

## Simulating

With either fix, simulate with the new SDF file as usual:

    iverilog -g2012 -gspecify -ginterconnect -s tb -Tmax -o sim.vvp \
        tb.v netlist.v primitives.v sky130_fd_sc_hd.v
    vvp -n sim.vvp

## The whole flow

`flow/` has a Makefile that runs all of this for a design: liberty file with
conditions, synthesis with yosys, SDF from OpenSTA, tristate delays,
simulation, and a pass or fail result. See `flow/README.md`.

## Example

`example/` has a netlist with one instance of each kind of affected cell and
a testbench that prints the delay of each arc. Set `R` to the
`sky130_fd_sc_hd` folder of the PDK (`<pdk>/sky130A/libs.ref/sky130_fd_sc_hd`).

With fix 1 (the last script call only adds the tristate disable delays):

    cd example
    ../lib_add_sdf_cond.py -v $R/verilog/sky130_fd_sc_hd.v -o lib $R/lib/sky130_fd_sc_hd__tt_025C_1v80.lib
    LIB=lib/sky130_fd_sc_hd__tt_025C_1v80.lib sta -no_splash -exit arcs.tcl
    ../sdf_split_arcs.py arcs.sdf arcs.arcs $R/verilog/sky130_fd_sc_hd.v -o arcs_fixed.sdf

With fix 2 alone:

    cd example
    R=$R sta -no_splash -exit arcs.tcl
    ../sdf_split_arcs.py arcs.sdf arcs.arcs $R/verilog/sky130_fd_sc_hd.v -o arcs_fixed.sdf

Then, for both:

    iverilog -g2012 -gspecify -ginterconnect -s tb -Tmax -DSDFFILE='"arcs_fixed.sdf"' \
        -o arcs.vvp tb.v arcs.v $R/verilog/primitives.v $R/verilog/sky130_fd_sc_hd.v
    vvp -n arcs.vvp

Compile with `-DSDFFILE='"arcs.sdf"'` after the fix 2 OpenSTA run to see the
delays of the original file. Some of the arcs, in ns:

| arc | OpenSTA | original SDF | fixed SDF |
|---|---|---|---|
| xor2 A rises, B=1 (X falls) | 0.189 | 0.281 | 0.189 |
| xor2 A falls, B=1 (X rises) | 0.437 | 0.394 | 0.437 |
| xnor2 A rises, B=1 (Y rises) | 0.272 | 0.464 | 0.272 |
| fa A falls, B=0 CIN=1 (SUM rises) | 0.700 | 0.570 | 0.700 |
| mux2 S falls, A0=1 A1=0 (X rises) | 0.365 | 0.272 | 0.365 |
| ebufn TE_B rises, A=1 (Z turns off) | 0.021 | 0.251 | 0.021 |

Both fixes give the same delays for every arc the testbench prints.

## Notes

- The conditions use `!` and `&`, which `vvp` in this source tree matches
  against the conditions of the specify paths. They are ordinary SDF, but
  the files have not been tried with other simulators.
- For fix 2 the SDF file must be laid out the way OpenSTA writes it, one
  entry per line, and the arc list must come from the same OpenSTA run.
- The scripts keep every byte of their input that they do not change, whatever
  its encoding and line ends.
- Tried with OpenSTA 3.1.0 and 3.2.0 (its `master` of 24 December 2026), and
  with `sky130_fd_sc_hd` only: all 18 liberty files of that library, the same
  67 pin pairs in each.
- The scripts need Python 3 and nothing outside its standard library.
