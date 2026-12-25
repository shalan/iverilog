// Check $timeskew, $fullskew and $setup with several events in one time step,
// and $timeskew with only the event_based flag.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ns

// Edges in one time step never violate a skew limit, in whatever order.
module skew(input a, input b);
  reg n0, n1, n2, n3;
  integer t = 0;
  always @(n0 or n1 or n2 or n3) t = t + 1;
  specify
    $timeskew(posedge a, negedge b, 5, n0);
    $timeskew(posedge a, negedge b, 0, n1);
    $fullskew(posedge a, negedge b, 5, 5, n2);
    $timeskew(posedge a, negedge b, 5, n3, 1);
  endspecify
endmodule

// The event based check becomes dormant only after it has reported.
module flags(input a, input b);
  reg n0, n1;
  integer timer = 0, event_based = 0;
  always @(n0) timer = timer + 1;
  always @(n1) event_based = event_based + 1;
  specify
    $timeskew(posedge a, negedge b, 50, n0);
    $timeskew(posedge a, negedge b, 50, n1, 1);
  endspecify
endmodule

// A data change in the clock's time step does not hide the one before it.
module setup(input c, input d);
  reg n;
  integer t = 0;
  always @(n) t = t + 1;
  specify $setup(d, posedge c, 5, n); endspecify
endmodule

module tb;
  reg a1 = 0, b1 = 1, a2 = 0, b2 = 1, a3 = 0, b3 = 1, c = 0, d = 0;
  integer fails = 0;
  skew ref_first(a1, b1);
  skew data_first(a2, b2);
  flags f(a3, b3);
  setup s(c, d);

  task check(input integer got, input integer expected, input [8*40:1] what);
    if (got !== expected) begin
      $display("FAILED %0s: %0d, expected %0d", what, got, expected);
      fails = fails + 1;
    end
  endtask

  initial begin
    #10 a1 = 1; b1 = 0; b2 = 0; a2 = 1;
    #20 a1 = 0; b1 = 1; b2 = 1; a2 = 0;
    #20 a1 = 1; b1 = 0; b2 = 0; a2 = 1;
    #20 check(ref_first.t, 0, "reference first");
    check(data_first.t, 0, "data first");

    a3 = 1;
    #10 b3 = 0;                 // in time
    #5 b3 = 1;
    #85 b3 = 0;                 // 100 after the reference
    #5 check(f.timer, 0, "timer based after data in time");
    check(f.event_based, 1, "event based, first late data");
    b3 = 1;
    #45 b3 = 0;
    #5 check(f.event_based, 1, "event based after its report");

    d = 1;
    #3 c = 1; d = 0;
    #5 check(s.t, 1, "setup, clock first");
    c = 0;
    #20 d = 1;
    #3 d = 0; c = 1;
    #5 check(s.t, 2, "setup, data first");
    if (fails == 0) $display("PASSED");
    $finish(0);
  end
endmodule
