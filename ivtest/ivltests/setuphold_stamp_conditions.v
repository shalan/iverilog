// Check that $setuphold/$recrem timestamp and timecheck conditions,
// negative limits and the run-time timing check switches work.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ps
primitive tchk_test_dff(q, d, clk, rb, notifier);
   output q; reg q;
   input d, clk, rb, notifier;
   table
      // d clk rb ntf : q : q+
         0  r  1  ?  : ? : 0;
         1  r  1  ?  : ? : 1;
         ?  f  ?  ?  : ? : -;
         *  ?  ?  ?  : ? : -;
         ?  ?  0  ?  : ? : 0;
         ?  ?  r  ?  : ? : -;
         ?  ?  ?  *  : ? : x;
   endtable
endprimitive

// The flop pattern of standard-cell libraries: the checks are enabled by a
// condition derived from the delayed reset, in the timestamp and timecheck
// positions, and the state element is driven by the delayed terminals.
module ff(input CLK, D, RESET_B, EN_STAMP, EN_CHECK, output Q);
   reg notifier;
   wire CLK_d, D_d, RESET_B_d;
   wire cond0 = RESET_B_d === 1'b1;
   tchk_test_dff u(Q, D_d, CLK_d, RESET_B_d, notifier);
   specify
      $recrem(posedge RESET_B, posedge CLK, 3, 3, notifier, EN_STAMP, EN_CHECK,
              RESET_B_d, CLK_d);
      $setuphold(posedge CLK, posedge D, 2, 1, notifier, cond0, cond0, CLK_d, D_d);
      $setuphold(posedge CLK, negedge D, 2, 1, notifier, cond0, cond0, CLK_d, D_d);
   endspecify
endmodule

module tb;
   reg clk = 0, d = 0, rb = 0, en_stamp = 1, en_check = 1;
   wire q;
   integer hits = 0, errors = 0;
   ff dut(clk, d, rb, en_stamp, en_check, q);
   always @(dut.notifier) hits = hits + 1;

   task expect_hits(input integer n, input expq, input [8*40:1] what);
      begin
         if (hits !== n || q !== expq) begin
            $display("FAILED: %0s: violations=%0d (expected %0d) q=%b (expected %b)",
                     what, hits, n, q, expq);
            errors = errors + 1;
         end
         hits = 0;
      end
   endtask

   initial begin
      // In reset: cond0 is false, a setup violation is not reported.
      #10 d = 1; #1 clk = 1; #5 clk = 0;
      #1 expect_hits(0, 1'b0, "setup while in reset");
      // Clean release and a clean capture.
      #10 rb = 1; d = 0; #10 d = 1; #5 clk = 1; #5 clk = 0;
      #1 expect_hits(0, 1'b1, "clean capture");
      // Setup violation: reported once, and the output goes to X.
      #10 d = 0; #1 clk = 1; #5 clk = 0;
      #1 expect_hits(1, 1'bx, "setup violation");
      // The next clean edge recovers.
      #10 clk = 1; #5 clk = 0;
      #1 expect_hits(0, 1'b0, "recovery from X");
      // Hold violation.
      #10 clk = 1; #0.5 d = 1; #5 clk = 0;
      #1 expect_hits(1, 1'bx, "hold violation");
      #10 clk = 1; #5 clk = 0;
      #1 expect_hits(0, 1'b1, "recovery from X");
      // Recovery violation, then the same events with the timestamp
      // condition false, then with the timecheck condition false.
      #10 rb = 0; #10 rb = 1; #1 clk = 1; #5 clk = 0;
      #1 expect_hits(1, 1'bx, "recovery violation");
      en_stamp = 0;
      #10 rb = 0; #10 rb = 1; #1 clk = 1; #5 clk = 0;
      #1 expect_hits(0, 1'b1, "timestamp condition false");
      en_stamp = 1; en_check = 0;
      #10 rb = 0; #10 rb = 1; #1 clk = 1; #5 clk = 0;
      #1 expect_hits(0, 1'b1, "timecheck condition false");
      if (errors == 0) $display("PASSED");
      $finish(0);
   end
endmodule
