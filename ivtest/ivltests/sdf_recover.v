// Check that errors and unsupported parts of an SDF file are reported, counted
// and cost no more than the entry that they are in.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ps
module cell2(input A, input B, output Y);
  assign Y = A ^ B;
  specify
    if (A) (B => Y) = (1);
    ifnone (B => Y) = (1);
    (A => Y) = (1);
  endspecify
endmodule

module pair(input A, output [1:0] Y);
  assign Y = {2{A}};
  specify (A *> Y) = (1); endspecify
endmodule

module tb;
  reg a = 0;
  wire [7:0] y;
  wire [1:0] yv;
  integer fails = 0;

  cell2 u0(a, 1'b0, y[0]);
  cell2 u1(a, 1'b0, y[1]);
  cell2 u2(a, 1'b0, y[2]);
  cell2 u3(a, 1'b0, y[3]);
  cell2 u4(a, 1'b0, y[4]);
  cell2 u5(a, 1'b0, y[5]);
  genvar g;
  generate for (g = 0; g < 2; g = g + 1) begin : gen
    cell2 u(a, 1'b0, y[6+g]);
  end endgenerate
  pair v(a, yv);

  generate for (g = 0; g < 8; g = g + 1) begin : w
    realtime last = 0;
    always @(y[g]) last = $realtime;
  end endgenerate

  task check(input integer idx, input realtime got, input real expected);
    if (got > expected + 0.001 || got < expected - 0.001) begin
      $display("FAILED u%0d: %0.3f, expected %0.3f", idx, got, expected);
      fails = fails + 1;
    end
  endtask

  initial begin
    $sdf_annotate("ivltests/sdf_recover.sdf", tb);
    #100 a = 1;
    #100;
    check(0, w[0].last - 100.0, 10.0);
    check(1, w[1].last - 100.0, 11.0);
    check(2, w[2].last - 100.0, 12.0);
    check(3, w[3].last - 100.0, 13.0);
    check(4, w[4].last - 100.0, 14.0);
    check(5, w[5].last - 100.0, 1.0);
    check(6, w[6].last - 100.0, 1.0);
    check(7, w[7].last - 100.0, 17.0);
    if (fails == 0) $display("PASSED");
    $finish(0);
  end
endmodule
