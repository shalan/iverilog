// Check $skew, $timeskew and $fullskew of vectors.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ns

// The change of any bit is an event of the vector.
module vector(input clk, input [3:0] d, input [1:0] cc, input e);
  reg n0, n1, n2;
  integer ts = 0, fs = 0, sk = 0;
  always @(n0) ts = ts + 1;
  always @(n1) fs = fs + 1;
  always @(n2) sk = sk + 1;
  specify
    $timeskew(posedge clk, d, 5, n0);
    $fullskew(posedge clk, d, 5, 5, n1);
    $skew(cc, e, 5, n2);
  endspecify
endmodule

module tb;
  reg clk = 0, e = 0;
  reg [3:0] dv = 0;
  reg [1:0] cv = 0;
  integer fails = 0;
  vector v(clk, dv, cv, e);

  task check(input integer got, input integer expected, input [8*40:1] what);
    if (got !== expected) begin
      $display("FAILED %0s: %0d, expected %0d", what, got, expected);
      fails = fails + 1;
    end
  endtask

  initial begin
    #100;
    v.fs = 0;                   // the start values at time 0 are events
    clk = 1;
    #3 dv = 4'b0001;
    #20 check(v.ts, 0, "timeskew of a vector");
    check(v.fs, 0, "fullskew of a vector");
    cv = 2'b01;
    #20 cv = 2'b11;
    #2 e = 1;
    #20 check(v.sk, 0, "skew from the last change of a vector");
    if (fails == 0) $display("PASSED");
    $finish(0);
  end
endmodule
