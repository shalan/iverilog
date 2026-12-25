// Check escaped names, comments and mistakes in the names of +tchk_off.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ns
module ff(input C, D);
  specify $setuphold(posedge C, D, 5, 5); endspecify
endmodule
module tb;
  reg c = 0, d = 0;
  ff u1(c, d);
  ff \u1#2 (c, d);
  ff \u1.x,y (c, d);
  ff \u[3] (c, d);
  genvar g;
  generate for (g = 0; g < 2; g = g + 1) begin : gen
    ff \core.reg[0] (c, d);
  end endgenerate
  initial begin
    #10 d = 1;
    #1 c = 1;
    #10 $display("end");
    $finish(0);
  end
endmodule
