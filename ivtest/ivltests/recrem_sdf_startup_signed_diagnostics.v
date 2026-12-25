// Copyright (c) 2026 Jerry Zhong
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ps/1ps

module reset_ff(input clk, d, rst_n);
   wire dc, dd, dr;
   specify
      $setuphold(posedge clk, posedge d, 1, 1,,,, dc, dd);
      $setuphold(posedge clk, negedge d, 1, 1,,,, dc, dd);
      $recrem(posedge rst_n, posedge clk, 1, 1,,,, dr, dc);
   endspecify
endmodule

module tb;
   reg clk, d, rst_n;
   reset_ff p(clk, d, rst_n);
   reset_ff n(clk, d, rst_n);

   initial begin
      // Some of the limits in these files leave no window, but later ones
      // replace them. Only the limits at the next event count, so there is
      // nothing to report.
      $sdf_annotate("ivltests/recrem_sdf_startup_signed_reject.sdf", tb);
      clk = 0; d = 1; rst_n = 0;
      #1 $sdf_annotate("ivltests/recrem_sdf_startup_signed_late.sdf", tb);
      #1 clk = 1;
      #1 rst_n = 1;
      #100 $display("PASSED");
      $finish(0);
   end
endmodule
