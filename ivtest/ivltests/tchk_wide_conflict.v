// Check that limits of a wide bus that cannot be met are solved in reasonable
// time and reported once for all bits.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ps
module mem(input CK, input [511:0] D);
  reg n;
  wire dCK;
  wire [511:0] dD;
  specify
    $setuphold(posedge CK, posedge D, -0.05, 0.10, n, , , dCK, dD);
    $setuphold(posedge CK, negedge D, 0.10, -0.05, n, , , dCK, dD);
  endspecify
endmodule
module tb;
  reg ck = 0;
  reg [511:0] d = 0;
  mem u(ck, d);
  initial begin
    #1 ck = 1;
    #1 $display("PASSED");
    $finish(0);
  end
endmodule
