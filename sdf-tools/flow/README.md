# From RTL to a checked SDF simulation

One `make` runs a design through synthesis, timing analysis and a gate-level
simulation with SDF delays and the timing checks of the cell library, and
fails if the simulation finds anything wrong.

    make                 the design in design/, clock period 10 ns
    make PERIOD=2.9      the same with a 2.9 ns clock
    make sta PERIOD=2.9  OpenSTA's timing report for that period
    make sim-func        the netlist without delays or timing checks
    make clean

It needs yosys, OpenSTA (`sta`), Python 3, the sky130 PDK, and `iverilog`
and `vvp` built from this source tree, first on `PATH` or named with
`IVERILOG=` and `VVP=`.

## What it does

1. `../lib_add_sdf_cond.py` writes a copy of the liberty file with
   conditions on the arcs that differ only in their sense. Done once and
   kept in `build/lib`.
2. yosys synthesizes the RTL and flattens its hierarchy. The one module of
   the netlist is named `<TOP>_gl`, so the RTL and the netlist can sit in one
   testbench.
3. OpenSTA reads the new liberty file and writes the SDF file.
4. `../sdf_split_arcs.py` adds the turn-off delays of tristate cells, which
   OpenSTA 3.1 does not write, and fills in the values that 3.2 leaves empty.
5. `iverilog` and `vvp` simulate the testbench with the SDF file
   (`-gspecify -ginterconnect -Tmax`).
6. `check_log.sh` checks the log. The run fails if there is a timing
   violation or an SDF error, if no delays were annotated (a testbench that
   does not call `$sdf_annotate`, or names another file), if the testbench
   does not print its pass line, or if `vvp` ends with an error.

Before every simulation the simulator itself is tested with `simcheck.v`: a
flop model with the kind of `$setuphold` a cell library declares must turn
its output to X on a violation. A simulator that skips such checks would
run the design without complaint and check nothing, so the flow stops
there instead.

Only the steps whose input files or settings changed are run again: another
`CORNER`, `SDC` file or `PERIOD` makes a new SDF file. The simulation always
runs.

## The example

`design/dut.v` is a small registered datapath (104 cells after synthesis)
and `design/tb.v` runs the RTL and the netlist side by side for 2,000
random cycles and compares their outputs at every clock edge.

    $ make PERIOD=2.9
    [5] simulation with SDF, PERIOD=2.9, -Tmax
    period=2.90 ns, 2000 cycles, 0 mismatches against RTL
    TEST PASSED
    design/tb.v:36: $finish called at 5805800 (1ps)
    SDF SUMMARY: build/dut_gl.sdf: 105 cells, 446 path delays, 234 timing checks and 300 wire delays annotated in tb.gl.
    timing violations: 0, timing check warnings: 0, SDF errors: 0, SDF warnings: 0, pass line: 1  (log: build/sim.log)
    PASSED

    $ make PERIOD=2.6
    Timing violation: $setuphold setup at 206.7 (module units), interval=0.073 limit=0.083, ...sky130_fd_sc_hd.v:47295, scope=tb.gl._156_
    ...
    timing violations: 10, timing check warnings: 0, SDF errors: 0, SDF warnings: 0, pass line: 0  (log: build/sim.log)
    error: the testbench did not print "TEST PASSED"
    FAILED

`make sta PERIOD=2.6` shows the same from the static side: a worst setup
slack of -0.27 ns, on the flop the simulation names.

## Your own design

    make TOP=mycore RTL="rtl/a.v rtl/b.v" TB=tb/tb.v PERIOD=5 CLOCK=clk

| variable | meaning | default |
|---|---|---|
| `TOP` | top module of the RTL | `dut` |
| `RTL` | RTL source files | `design/dut.v` |
| `TB`, `TB_TOP` | testbench file and its top module | `design/tb.v`, `tb` |
| `CLOCK`, `PERIOD` | clock port and period in ns | `clk`, `10` |
| `SDC` | constraints file, used in place of `CLOCK` and `PERIOD` in OpenSTA | none |
| `PASS` | line the testbench prints when its own checks pass | `TEST PASSED` |
| `VVP_ARGS` | run-time arguments, such as `+tchk_off_file=sync_flops.txt` | none |
| `IVFLAGS` | extra `iverilog` arguments | none |
| `PDK_ROOT`, `PDK`, `SCL`, `CORNER` | where the library is | `~/.ciel`, `sky130A`, `sky130_fd_sc_hd`, `tt_025C_1v80` |
| `DELAY` | value of the SDF triples to use, `min` or `max` | `max` |
| `BUILD` | folder for everything that is generated | `build` |

The testbench has to follow three rules:

- It instantiates the netlist as module `<TOP>_gl`. It may instantiate the
  RTL module `<TOP>` next to it; the RTL files are compiled too.
- It annotates the netlist instance when `SDF` is defined:
  ``$sdf_annotate(`SDFFILE, <instance>);``
- It prints the `PASS` line when its own checks pass. It gets the clock
  period as the macro `PERIOD`.

The Makefile can be used from another folder with `make -f <path>/Makefile`;
file names are then relative to the folder `make` runs in.

## Limits

- Tried with `sky130_fd_sc_hd`, yosys 0.68, OpenSTA 3.1.0 and 3.2.0, and on
  macOS only.
- One clock, unless an `SDC` file is given. The SDF delays do not depend on
  the clock period; `PERIOD` sets the testbench's clock and the constraint
  of `make sta`.
- The synthesis script is the shortest one that works (`synth`,
  `dfflibmap`, `abc`): no buffering, no sizing, no clock tree, no placement,
  so wire delays in the SDF file are zero. For a placed and routed design,
  take the netlist and the parasitics from that flow and keep steps 1 and
  3 to 6.
