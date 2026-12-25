// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ps/1ps
module observed(clk, other, d, q);
  input clk, other, d;
  output reg q;
  wire dc,dd;
  reg note;
  initial note=0;
  time last_clock;
  always @(posedge dc) begin
    last_clock=$time;
    q<=dd;
  end
  specify
    $setuphold(posedge clk, negedge d, 0,0,note,,,dc,dd);
    $hold(posedge other, negedge d, 1);
  endspecify
endmodule
module tb;
  reg clk, other, d;
  wire q0,q1;
  observed distinct(clk,other,d,q0), tied(clk,clk,d,q1);
  integer tied_clock;
  initial begin
    // A second formal pin consumes the same physical clock inside tied. Its
    // check measures the undelayed clock, so the negative SETUP is usable.
    tied_clock=1000;
`ifndef INTEGER_ONLY
    // This SETUP rounds to zero ticks and needs no delayed clock.
    $shc_put("tb.tied",-0.4,236,"real");
`endif
`ifndef FRACTIONAL_ONLY
    $shc_put("tb.tied",-4,236,"real");
    tied_clock=1005;
`endif
    $shc_put("tb.distinct",-4,236,"real");
    clk=0; other=0; d=1;
    #1;
`ifdef FRACTIONAL_ONLY
    $shc_watch("tb.tied","setuphold","clk","posedge","d","negedge",
               0,0,236,236,"note",1'b0,1,1002);
`else
    $shc_watch("tb.tied","setuphold","clk","posedge","d","negedge",
               -4,0,236,236,"note",1'b0,0);
`endif
    $shc_watch("tb.distinct","setuphold","clk","posedge","d","negedge",
               -4,0,236,236,"note",1'b0,0);
    $shc_watch("tb.tied","hold","other","posedge","d","negedge",1,1,"",1'bx,0);
    $shc_watch("tb.distinct","hold","other","posedge","d","negedge",1,1,"",1'bx,0);
    $shc_start;
    #999 clk=1;
    // Before the window that starts at 1004, but inside a HOLD of 236.
    #2 d=0;
    #10;
    if (tied.last_clock !== tied_clock || distinct.last_clock !== 1005 ||
        q0 !== 1'b0 || q1 !== (tied_clock == 1000))
      $display("FAILED: clock=%0d/%0d Q=%b%b",tied.last_clock,distinct.last_clock,q0,q1);
    else
      $shc_finish;
    $finish(0);
  end
endmodule
