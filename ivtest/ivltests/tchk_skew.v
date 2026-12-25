// $skew, $timeskew (timer and event based), $fullskew and $nochange.
// With -DSDF the limits come from SKEW, BIDIRECTSKEW and NOCHANGE.
`timescale 1ns/1ps
module skcell(input clk1, clk2, en, we, input [1:0] addr);
  reg n_skew, n_ts, n_tse, n_fs, n_fse, n_nc;
  specify
    $skew(posedge clk1, posedge clk2, 2.0, n_skew);
    $timeskew(posedge clk1 &&& en, posedge clk2, 2.0, n_ts);          // timer based
    $timeskew(posedge clk1 &&& en, posedge clk2, 2.0, n_tse, 1);      // event based
    $fullskew(posedge clk1, posedge clk2, 2.0, 3.0, n_fs);            // timer based
    $fullskew(posedge clk1, posedge clk2, 2.0, 3.0, n_fse, 1);        // event based
    $nochange(posedge we, addr, 1.0, 0.5, n_nc);
  endspecify
endmodule

module tb;
  reg clk1 = 0, clk2 = 0, en = 1, we = 0;
  reg [1:0] addr = 0;
  integer c_skew = 0, c_ts = 0, c_tse = 0, c_fs = 0, c_fse = 0, c_nc = 0, fails = 0;
  skcell u(clk1, clk2, en, we, addr);
  always @(u.n_skew) c_skew = c_skew + 1;
  always @(u.n_ts)   c_ts = c_ts + 1;
  always @(u.n_tse)  c_tse = c_tse + 1;
  always @(u.n_fs)   c_fs = c_fs + 1;
  always @(u.n_fse)  c_fse = c_fse + 1;
  always @(u.n_nc)   c_nc = c_nc + 1;

  task expect_counts(input [8*48:1] what, input integer sk, ts, tse, fs, fse, nc);
    begin
      if (c_skew !== sk || c_ts !== ts || c_tse !== tse || c_fs !== fs || c_fse !== fse || c_nc !== nc) begin
        $display("FAIL %0s: skew=%0d timeskew=%0d/%0d fullskew=%0d/%0d nochange=%0d, expected %0d %0d/%0d %0d/%0d %0d",
                 what, c_skew, c_ts, c_tse, c_fs, c_fse, c_nc, sk, ts, tse, fs, fse, nc);
        fails = fails + 1;
      end else $display("PASS %0s", what);
      c_skew = 0; c_ts = 0; c_tse = 0; c_fs = 0; c_fse = 0; c_nc = 0;
    end
  endtask

  initial begin
`ifdef SDF
    $sdf_annotate("ivltests/tchk_skew.sdf", u);
`endif
    #100 clk1 = 1; #1 clk2 = 1; #49 clk1 = 0; clk2 = 0;
    #10 expect_counts("clk2 1 after clk1", 0, 0, 0, 0, 0, 0);
    // clk2 5 after clk1. The timers report at 202; the late event at 205
    // starts the other wait of $fullskew, which runs out at 208.
    #40 clk1 = 1; #5 clk2 = 1; #45 clk1 = 0; clk2 = 0;
`ifdef SDF
    #10 expect_counts("clk2 5 after clk1, SDF limits 6", 0, 0, 0, 0, 0, 0);
`else
    #10 expect_counts("clk2 5 after clk1", 1, 1, 1, 2, 1, 0);
`endif
    // clk2 first: late for $skew against the old clk1; the timer $timeskew
    // gets no clk2 after this clk1; $fullskew is satisfied in this order.
    #40 clk2 = 1; #1 clk1 = 1; #49 clk1 = 0; clk2 = 0;
`ifdef SDF
    // The event based $timeskew has not reported yet, so it is as active as $skew.
    #10 expect_counts("clk2 1 before clk1", 1, 1, 1, 0, 0, 0);
`else
    #10 expect_counts("clk2 1 before clk1", 1, 1, 0, 0, 0, 0);
`endif
    // reference condition false: $timeskew is dormant
    #20 en = 0;
    #20 clk1 = 1; #10 clk2 = 1; #40 clk1 = 0; clk2 = 0;
    #10 expect_counts("condition false, clk2 10 after clk1", 1, 0, 0, 2, 1, 0);
    #20 en = 1;
    #20 clk1 = 1; clk2 = 1; #50 clk1 = 0; clk2 = 0;
    #10 expect_counts("both in one time step", 0, 0, 0, 0, 0, 0);

    // $nochange: window from 1.0 before the rising edge of we to 0.5 after its falling edge
    #40 addr = 2'b01; #2 we = 1; #8 we = 0; #1 addr = 2'b10;
`ifdef SDF
    #9 expect_counts("addr 2 before and 1 after we, SDF offsets 3/2", 0, 0, 0, 0, 0, 2);
`else
    #9 expect_counts("addr 2 before and 1 after we", 0, 0, 0, 0, 0, 0);
`endif
    #30 addr = 2'b00; #0.5 we = 1; #9.5 we = 0;
    #10 expect_counts("addr 0.5 before we", 0, 0, 0, 0, 0, 1);
    #30 we = 1; #5 addr = 2'b11; #5 we = 0;
    #10 expect_counts("both addr bits change while we is high", 0, 0, 0, 0, 0, 1);
    #30 we = 1; #10 we = 0; #0.3 addr = 2'b10;
    #9.7 expect_counts("addr 0.3 after we", 0, 0, 0, 0, 0, 1);
    if (fails == 0) $display("PASSED"); else $display("FAILED %0d", fails);
    $finish;
  end
endmodule
