# Gate-level simulation with SDF timing on Icarus Verilog

An open-source flow can take a design from RTL to layout: yosys synthesizes it, OpenROAD places and routes it, and OpenSTA signs off the timing and writes an SDF file with the delay of every cell and wire. One step is usually left out: simulating the final netlist with those delays and with the timing checks of the cell library switched on. That simulation catches what static timing analysis does not look at, such as a wrong constraint, a false-path exception that was not false, a clock-domain crossing without a synchronizer, or a reset released too close to a clock edge.

[shalan/iverilog](https://github.com/shalan/iverilog) is a fork of Icarus Verilog that makes this simulation work for standard-cell netlists. It was developed and tested against the SkyWater sky130 library (`sky130_fd_sc_hd`) with SDF files from OpenSTA. This post explains what was missing, shows four examples, and lists what the fork does not do yet.

*Updated on 25 December 2026: the fork now includes the original project's changes up to 20 December. The original has gained some of the same features in the meantime, so all comparisons below were measured again.*

## What was missing

When this work started, in early December 2026, Icarus Verilog printed this for every flop of a sky130 netlist:

```text
warning: $setuphold timestamp/timecheck conditions are not currently supported; skipping this timing check.
```

Every flop in the library declares its setup, hold, recovery and removal checks in this form, so none of them was active. The simulation still ran and printed results, but they were the results of a netlist with cell delays and no timing checks: a flop whose data arrives too late captured something, and nothing told you.

The original project has since added these conditions itself, and its current version checks the flops. These gaps remain there, and the fork closes them:

- **Negative limits.** The flops in the examples below have a negative hold time, and OpenSTA writes it as it is. To model that, a simulator has to delay the clock and data inside the cell, per instance, from separate `SETUP` and `HOLD` entries. The original can do that when it reads the setup limit first. OpenSTA writes the hold limit first, and then the original sets it to zero and reports violations that are not there.
- **SDF constructs.** `INCREMENT` on cell delays, `PORT` and `DEVICE` delays, pulse limits, and cell delays that have a `RETAIN` part are not applied.
- **Models other than standard cells.** Memory and macro models put whole buses in their timing checks (`$setup(addr, posedge clk, ...)`). That is a compile error.
- **Control.** There is no way to switch checks off for one instance, such as the first flop of a synchronizer.

Of 62 small checks of SDF and timing-check features, the original's current version passes 54 and the fork all 62.

## Example 1: one flop

A single sky130 flop, with the limits OpenSTA wrote for it in the design of example 2. Taking the maximum values, a rising `D` must be stable from 83 ps before the clock edge until 55 ps before it; for a falling `D` the window is 143 ps to 73 ps before the edge. Both hold times are negative.

```verilog
`timescale 1ns/1ps
module tb;
  reg clk = 0, d = 0, rst_n = 0;
  wire q;
  sky130_fd_sc_hd__dfrtp_1 ff (.CLK(clk), .D(d), .RESET_B(rst_n), .Q(q));

  always #5 clk = ~clk;                 // rising edges at 5, 15, 25, 35 ns
  always @(q) $display("%7.3f ns  q = %b", $realtime, q);

  initial begin
    $sdf_annotate("ff.sdf", ff);
    #1     rst_n = 1;
    #2     d = 1;     //  3.000 ns: 2 ns before the edge at 5, plenty of time
    #11.97 d = 0;     // 14.970 ns: 30 ps before the edge at 15
    #19.95 d = 1;     // 34.920 ns: 80 ps before the edge at 35
    #5 $finish;
  end
endmodule
```

`ff.sdf`:

```text
(DELAYFILE
 (SDFVERSION "3.0")
 (DESIGN "tb")
 (DIVIDER .)
 (TIMESCALE 1ns)
 (CELL
  (CELLTYPE "sky130_fd_sc_hd__dfrtp_1")
  (INSTANCE)
  (DELAY
   (ABSOLUTE
    (IOPATH CLK Q (0.35::0.40) (0.33::0.38))
    (IOPATH RESET_B Q () (0.25::0.30))))
  (TIMINGCHECK
   (REMOVAL (posedge RESET_B) (posedge CLK) (0.296::0.296))
   (RECOVERY (posedge RESET_B) (posedge CLK) (-0.228::-0.228))
   (HOLD (posedge D) (posedge CLK) (-0.043::-0.055))
   (HOLD (negedge D) (posedge CLK) (-0.053::-0.073))
   (SETUP (posedge D) (posedge CLK) (0.069::0.083))
   (SETUP (negedge D) (posedge CLK) (0.121::0.143)))))
```

The second change of `D` comes 30 ps before the clock edge. That is after the window has closed, so it is legal and the flop must keep the old value for one more cycle. The third change is inside the window, so it is a violation.

The original simulator:

```text
SDF ERROR: ff.sdf:16: nonpositive SETUPHOLD window in tb.ff; negative HOLD must be zero.
SDF ERROR: ff.sdf:17: nonpositive SETUPHOLD window in tb.ff; negative HOLD must be zero.
  ...
  5.400 ns  q = 1
Timing violation: $setuphold setup at 15 (module units), interval=0.03 limit=0.143, sky130_fd_sc_hd.v:47296, scope=tb.ff
 15.380 ns  q = x
 25.380 ns  q = 0
Timing violation: $setuphold setup at 35 (module units), interval=0.08 limit=0.083, sky130_fd_sc_hd.v:47295, scope=tb.ff
 35.400 ns  q = x
```

The fork:

```text
  5.400 ns  q = 1
 25.380 ns  q = 0
Timing violation: $setuphold setup at 35 (module units), interval=0.08 limit=0.083, sky130_fd_sc_hd.v:47295, scope=tb.ff
 35.380 ns  q = x
```

Both report the real violation at 35 ns, and the flop output goes to X, which is what the library model is written to do. The difference is at 15 ns. The original has set the negative hold time to zero, so for it the window lasts until the clock edge: it reports a violation that is not there, and the X spreads into the design. The fork keeps the limit, and the flop keeps its old value.

## Example 2: a small design with the clock too fast

A small datapath (104 cells, 26 flops) synthesized with yosys, with SDF from OpenSTA, simulated next to its RTL for 2,000 random cycles. The clock period is then shortened until the netlist stops matching.

| clock period | simulator, SDF file | violations reported | cycles with wrong output | of those, output is X |
|---|---|---|---|---|
| 2.9 ns | all combinations below | 0 | 0 | 0 |
| 2.6 ns | original of early December, OpenSTA file | 0 | 2 | 0 |
| 2.6 ns | original now, or fork, OpenSTA file | 7 | 9 | 7 |
| 2.6 ns | original now, or fork, corrected file (example 3) | 10 | 10 | 10 |

At 2.6 ns the simulator without the flop checks gives two wrong results in 2,000 cycles and no message. A testbench that does not compare against RTL in every cycle would pass. With the checks, the flop and the time are named:

```text
Timing violation: $setuphold setup at 206.7 (module units), interval=0.073 limit=0.083, sky130_fd_sc_hd.v:47295, scope=tb.gl._156_
```

The two simulators agree here because in this design no data changes between the end of the hold window and the clock edge. While reading the SDF file the original prints 52 errors about negative hold times and 78 warnings.

## Example 3: XOR cells in an OpenSTA SDF file

This one is not a simulator defect, but it changes the delays of every XOR, XNOR, multiplexer and adder cell, so it belongs here.

An XOR has two timing arcs from `A` to `X`: when `B` is 0 the output follows `A`, when `B` is 1 it is inverted, and the two have different delays. The sky130 liberty file gives the two arcs without a condition, and OpenSTA writes them as two plain entries with the same pins:

```text
(IOPATH A X (0.437::0.437) (0.189::0.189))
(IOPATH A X (0.394::0.394) (0.281::0.281))
```

A simulator applies them in order, so the second replaces the first for every state of the cell. In the design of example 2, 34 pin pairs are affected; in a 2,816-cell multiplier, 1,776. The fork warns about it:

```text
SDF WARNING: dut.sdf: 34 IOPATH entries repeat the pins of an earlier entry of the same cell and replace it on every path between them (list them with the vvp flag -sdf-warn).
```

The fix is to give those entries the conditions of the cell's Verilog model:

```text
(COND B (IOPATH A X (0.437::0.437) (0.189::0.189)))
(COND !B (IOPATH A X (0.394::0.394) (0.281::0.281)))
```

Delays of single cells, simulated against what OpenSTA reports for the same arc:

| arc | OpenSTA | OpenSTA's SDF file | corrected SDF file |
|---|---|---|---|
| xor2, A rises with B=1 | 0.189 ns | 0.281 ns | 0.189 ns |
| xnor2, A rises with B=1 | 0.272 ns | 0.464 ns | 0.272 ns |
| fa, A falls with B=0, CIN=1 | 0.700 ns | 0.570 ns | 0.700 ns |
| mux2, S falls with A0=1, A1=0 | 0.365 ns | 0.272 ns | 0.365 ns |

The [`sdf-tools`](https://github.com/shalan/iverilog/tree/master/sdf-tools) folder of the repository has scripts for two ways of getting there. The better one adds the conditions to a copy of the liberty file, once per library, so that OpenSTA writes them itself:

```bash
lib_add_sdf_cond.py -v $R/verilog/sky130_fd_sc_hd.v -o newlib $R/lib/sky130_fd_sc_hd__tt_025C_1v80.lib
```

The delay tables are copied unchanged, so the timing results of OpenSTA stay the same. The other way rewrites an SDF file that already exists. It also adds the turn-off delays of tristate cells, which OpenSTA 3.1 leaves out whatever the liberty file says.

The folder also has the netlist and testbench behind the table above.

Both causes are reported to the projects that can remove them.

- The missing turn-off delays: fixed in OpenSTA on 11 December 2026 ([parallaxsw/OpenSTA#596](https://github.com/parallaxsw/OpenSTA/issues/596)). With version 3.2, built from its current source, a tristate buffer turns off after 0.021 ns, as OpenSTA itself reports, where the SDF file of 3.1 gave 0.251 ns. The script in `sdf-tools` accepts files from both.
- The missing conditions in the library: reported to the PDK's builders ([fossi-foundation/open-pdks#594](https://github.com/fossi-foundation/open-pdks/issues/594)), with the corrected liberty files proposed in [fossi-foundation/skywater-pdk-libs-sky130_fd_sc_hd#8](https://github.com/fossi-foundation/skywater-pdk-libs-sky130_fd_sc_hd/pull/8). Until they are in the PDK, the script is needed.

## Example 4: a memory model

Macro models check whole buses. This is a compile error in the original (`$setup data must be a local scalar logic or bit signal`):

```verilog
module ram16x8 (input clk, input we, input [3:0] addr, input [7:0] din,
                output reg [7:0] dout);
  reg [7:0] mem [0:15];
  reg notifier;
  always @(posedge clk) begin
    if (we) mem[addr] <= din;
    dout <= mem[addr];
  end
  always @(notifier) dout <= 8'bx;
  specify
    $setup(addr, posedge clk, 0.2, notifier);
    $hold(posedge clk, addr, 0.1, notifier);
  endspecify
endmodule
```

In the fork each bit is checked on its own, and bits that violate in the same time step give one message and one notifier toggle. A testbench that writes one word, reads it back, and then changes all four address bits 100 ps before the clock prints:

```text
 15.000 ns  dout = 5a
Timing violation: $setup at 25 (module units), interval=0.1 limit=0.2, ram.v:14, scope=tb.ram
 25.000 ns  dout = xx
```

Bit selects and part selects (`addr[3]`, `din[7:4]`) work as terminals too, and an SDF entry can set the limit for the whole bus or for one bit.

## Switching checks off

Some violations are expected: the first flop of a synchronizer, or everything during a reset sequence that is not meant to be timed. These are run-time options, so the design is not recompiled:

```text
vvp -n sim.vvp +tchk_off=tb.dut.u_sync.ff0      one instance and everything below it
vvp -n sim.vvp +tchk_off_file=sync_flops.txt    a list of instances
vvp -n sim.vvp +no_notifier                     report violations, leave the flop outputs alone
vvp -n sim.vvp +notimingchecks                  no checks at all
```

In the 2.6 ns run of example 2, turning off the checks of flop `_156_` leaves 3 of the 7 violations.

## Speed

Gate-level simulation is slow, so the simulator's run-time engine got attention too. On a 2,816-cell sky130 multiplier, 3,000 clock cycles, counted in executed instructions because they do not depend on what else the machine is doing:

| simulation | original | fork | change |
|---|---|---|---|
| with SDF | 192 billion | 77 billion | 60 % fewer |
| cell delays and checks from the library, no SDF | 102 billion | 70 billion | 31 % fewer |
| no timing | 30.8 billion | 19.0 billion | 38 % fewer |

The results of the simulations are identical. The gain comes from three places: reading single bits of a bus that is driven bit by bit, as every bus in a synthesized netlist is; the bookkeeping of delayed transitions on cell paths and wires; and reading the SDF file, where finding each cell took a search through the whole netlist.

## Also in the fork

- `$recrem` gets the same treatment as `$setuphold`: conditions, negative limits, annotation from SDF.
- `$skew`, `$timeskew`, `$fullskew` and `$nochange` are checked, and annotated from SDF `SKEW`, `BIDIRECTSKEW` and `NOCHANGE`.
- SDF `INCREMENT` adds to the existing delay; `PORT` and `DEVICE` delays are applied; `PATHPULSE`, `PATHPULSEPERCENT` and pulse limits given with a delay are applied.
- An SDF entry that is malformed or not supported is skipped and counted, and the rest of the file is still read.
- `vvp -sdf-summary` prints one line per SDF file with the number of delays and limits it set. A file that does not fit the netlist shows as zeros.

## Trying it

Build it like Icarus Verilog itself (it needs autoconf, gperf, flex and bison; on macOS put Homebrew's bison first on `PATH`):

```bash
git clone https://github.com/shalan/iverilog && cd iverilog
sh autoconf.sh && ./configure --prefix=$HOME/iverilog-gls && make -j8 && make install
```

Then, with `R` set to the `sky130_fd_sc_hd` folder of the PDK:

```bash
iverilog -g2012 -gspecify -ginterconnect -s tb -Tmax -o sim.vvp \
    tb.v netlist.v $R/verilog/primitives.v $R/verilog/sky130_fd_sc_hd.v
vvp -n sim.vvp
```

- `-gspecify` turns on cell delays and timing checks, `-ginterconnect` the wire delays of the SDF file.
- `-Tmax` or `-Tmin` is needed with OpenSTA files. They hold a minimum and a maximum value and no typical one, so the default gives zero delays.
- `-s tb` names the top module. Without it every unused library cell is a top module too, and one of them does not elaborate on its own.
- On macOS, put every option before the first source file.

The files of examples 1 and 4 are in [`blog/examples`](https://github.com/shalan/iverilog/tree/master/blog/examples):

```bash
iverilog -g2012 -gspecify -s tb -Tmax -o ff.vvp ff.v $R/verilog/primitives.v $R/verilog/sky130_fd_sc_hd.v
vvp -n ff.vvp
```

```bash
iverilog -g2012 -gspecify -s tb -o ram.vvp ram.v
vvp -n ram.vvp
```

## The whole flow with one command

The steps above, and the SDF fixes of example 3, are tied together by a Makefile in [`sdf-tools/flow`](https://github.com/shalan/iverilog/tree/master/sdf-tools/flow). It takes a design from RTL to a gate-level simulation with timing and ends in a pass or a fail:

1. write the copy of the liberty file with conditions (once per library),
2. synthesize the RTL with yosys,
3. have OpenSTA write the SDF file,
4. add the turn-off delays of tristate cells,
5. simulate the testbench with the SDF file,
6. fail on a timing violation, an SDF error, a netlist that got no delays, or a testbench that does not print its pass line.

With the fork's `iverilog` and `vvp` first on `PATH`, and the PDK under `~/.ciel` or named with `PDK_ROOT`, the folder's example, which is the design of example 2, runs like this:

```bash
cd sdf-tools/flow
make PERIOD=2.9
```

```text
[1] liberty file with conditions: build/lib/sky130_fd_sc_hd__tt_025C_1v80.lib
[2] synthesis: build/dut_gl.v
[3] SDF from OpenSTA: build/dut_gl.sta.sdf
[4] tristate turn-off delays: build/dut_gl.sdf
[5] simulation with SDF, PERIOD=2.9, -Tmax
period=2.90 ns, 2000 cycles, 0 mismatches against RTL
TEST PASSED
design/tb.v:36: $finish called at 5805800 (1ps)
SDF SUMMARY: build/dut_gl.sdf: 105 cells, 446 path delays, 234 timing checks and 300 wire delays annotated in tb.gl.
timing violations: 0, timing check warnings: 0, SDF errors: 0, SDF warnings: 0, pass line: 1  (log: build/sim.log)
PASSED
```

```bash
make PERIOD=2.6
```

```text
Timing violation: $setuphold setup at 206.7 (module units), interval=0.073 limit=0.083, sky130_fd_sc_hd.v:47295, scope=tb.gl._156_
...
timing violations: 10, timing check warnings: 0, SDF errors: 0, SDF warnings: 0, pass line: 0  (log: build/sim.log)
error: the testbench did not print "TEST PASSED"
FAILED
```

`make sta PERIOD=2.6` gives OpenSTA's view of the same clock: a worst setup slack of -0.27 ns, on the flop the simulation names first.

Before each simulation the Makefile tests the simulator itself on a small flop model, and stops if a violation there does not turn the output to X. Without that test, a simulator that skips the flop checks would run the design, print `TEST PASSED`, and have checked nothing.

For another design, set `TOP`, `RTL`, `TB`, `CLOCK` and `PERIOD`; the folder's README lists the variables and the three rules a testbench has to follow. The synthesis step is yosys alone, with no placement or routing, so the wire delays in the SDF file are zero. For a placed and routed design, bring the netlist and the parasitics from that flow and keep the other steps.

## What it does not do

- The `RETAIN` part of a cell delay is ignored. `PORT` delays on vector ports, `DEVICE` on cells without specify paths, `NETDELAY`, and pulse limits on wires are not applied.
- A timing-check terminal cannot be a non-constant select or an element of an array.
- An SDF condition must be written the way the cell model writes it: `(COND B==1'b1 ...)` does not match `if (B)`.
- The work was tested with one library (`sky130_fd_sc_hd`), SDF from OpenSTA, and on macOS only. Icarus Verilog's own regression suite, with the tests of this fork added, passes with no failures.
- Negative limits are handled differently from the original project: the fork keeps the limits as annotated and works out the delays per instance once all entries are read, because OpenSTA writes setup and hold as separate entries. The original looks at each entry as it is read, and sets a negative limit to zero when it does not fit the other one at that moment. About 40 tests that came with the original's changes expect that and were changed in the fork.

"The original" in this post is Icarus Verilog's development branch of 20 December 2026 (commit `eb2f75a2a`), which the fork includes; "the original of early December" is commit `9044170`. The changes are being proposed to the original project in small steps. The first is a switch for the timing checks ([steveicarus/iverilog#2140](https://github.com/steveicarus/iverilog/pull/2140)).
