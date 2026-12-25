// Check an output with a path to the whole vector and paths to single bits.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ns
module m(input [1:0] A, input S, output [1:0] Y);
  assign Y = S ? ~A : A;
  specify
    (A[0] => Y[0]) = 3;
    (A[1] => Y[1]) = 3;
    (S *> Y) = 7;
  endspecify
endmodule
module tb;
  reg [1:0] a = 0;
  reg s = 0;
  wire [1:0] y;
  time last = 0;
  m u(a, s, y);
  always @(y) last = $time;
  initial begin
    #100 a = 2'b11;
    #20 if (y !== 2'b11 || last != 103) $display("FAILED: A to Y, %b at %0d", y, last);
    else begin
      s = 1;
      #20 if (y !== 2'b00 || last != 127) $display("FAILED: S to Y, %b at %0d", y, last);
      else $display("PASSED");
    end
    $finish(0);
  end
endmodule
