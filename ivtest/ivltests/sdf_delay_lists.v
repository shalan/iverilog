// Check the delay lists of SDF IOPATH entries: empty values, lists that leave
// out their last values, and increments, for every kind of transition.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ns

// The new output value is chosen by the test bench in V.
module six(input A, output Y);
  reg V = 0;
  assign Y = V;
  specify (A => Y) = (1, 2, 3, 4, 5, 6); endspecify
endmodule

module two(input A, output Y);
  reg V = 0;
  assign Y = V;
  specify (A => Y) = (1, 2); endspecify
endmodule

module tb;
  reg a = 0;
  wire [7:0] y;
  integer fails = 0;

  six u0(a, y[0]);      // () (50)
  six u1(a, y[1]);      // (40) () (60)
  six u2(a, y[2]);      // four values
  six u3(a, y[3]);      // eight values
  six u4(a, y[4]);      // INCREMENT () (50)
  six u5(a, y[5]);      // () () ()
  two u6(a, y[6]);      // () (50)
  two u7(a, y[7]);      // two entries that add up, then a PATHPULSE

  genvar g;
  generate for (g = 0; g < 8; g = g + 1) begin : w
    time last = 0;
    always @(y[g]) last = $time;
  end endgenerate

  // One digit group per instance, three digits each, u0 last.
  task change(input to, input [8*2:1] what, input [8*12-1:0] expected);
    time start;
    reg [8*12-1:0] got;
    integer idx;
    begin
      start = $time;
      a = ~a;
      u0.V = to; u1.V = to; u2.V = to; u3.V = to;
      u4.V = to; u5.V = to; u6.V = to; u7.V = to;
      #300;
      got = {delay(w[7].last, start), delay(w[6].last, start),
             delay(w[5].last, start), delay(w[4].last, start),
             delay(w[3].last, start), delay(w[2].last, start),
             delay(w[1].last, start), delay(w[0].last, start)};
      if (got !== expected) begin
        $display("FAILED %0s: got %0d %0d %0d %0d %0d %0d %0d %0d, expected %0d %0d %0d %0d %0d %0d %0d %0d",
                 what,
                 got[0*12+:12], got[1*12+:12], got[2*12+:12], got[3*12+:12],
                 got[4*12+:12], got[5*12+:12], got[6*12+:12], got[7*12+:12],
                 expected[0*12+:12], expected[1*12+:12], expected[2*12+:12],
                 expected[3*12+:12], expected[4*12+:12], expected[5*12+:12],
                 expected[6*12+:12], expected[7*12+:12]);
        fails = fails + 1;
      end
    end
  endtask

  function [11:0] delay(input time last, input time start);
    delay = last - start;
  endfunction

  function [8*12-1:0] list(input integer d0, d1, d2, d3, d4, d5, d6, d7);
    list = {d7[11:0], d6[11:0], d5[11:0], d4[11:0], d3[11:0], d2[11:0], d1[11:0], d0[11:0]};
  endfunction

  initial begin
    $sdf_annotate("ivltests/sdf_delay_lists.sdf", tb);
    #300;
    //                    u0  u1  u2  u3  u4 u5  u6  u7
    change(1'b1, "01", list( 1, 40, 11, 21,  1, 1,  1, 71));
    change(1'b0, "10", list(50,  2, 12, 22, 52, 2, 50, 72));
    change(1'bz, "0z", list( 3, 60, 13, 23,  3, 3,  1, 73));
    change(1'b1, "z1", list( 4, 40, 14, 24,  4, 4,  1, 71));
    change(1'bz, "1z", list(50, 60,  5, 25, 55, 5, 50, 74));
    change(1'b0, "z0", list(50,  6,  6, 26, 56, 6, 50, 72));
    if (fails == 0) $display("PASSED");
    $finish(0);
  end
endmodule
