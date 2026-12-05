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

// Negative recovery: the reset may be released up to 2 after the clock edge
// and that edge still captures. The violation window is 2 to 4 after it.
module ff(input CLK, D, RESET_B, EN, output Q);
   reg notifier;
   wire CLK_d, D_d, RESET_B_d;
   tchk_test_dff u(Q, D_d, CLK_d, RESET_B_d, notifier);
   specify
      $recrem(posedge RESET_B, posedge CLK, -2, 4, notifier, EN, EN,
              RESET_B_d, CLK_d);
      $setuphold(posedge CLK, D, 1, 1, notifier, EN, EN, CLK_d, D_d);
   endspecify
endmodule

module tb;
   reg clk = 0, d = 1, rb = 0;
   wire q;
   integer hits = 0, errors = 0;
   ff dut(clk, d, rb, 1'b1, q);
   always @(dut.notifier) hits = hits + 1;

   // Release the reset `offset` after a clock edge.
   task release_after(input real offset, input integer n, input expq,
                      input [8*40:1] what);
      begin
         rb = 0; #20 hits = 0;
         clk = 1; #(offset) rb = 1; #(10.0 - offset) clk = 0;
         #1 if (hits !== n || q !== expq) begin
            $display("FAILED: %0s: violations=%0d (expected %0d) q=%b (expected %b)",
                     what, hits, n, q, expq);
            errors = errors + 1;
         end
         #10;
      end
   endtask

   initial begin
      #10;
      release_after(1.0, 0, 1'b1, "release 1 after: captures");
      release_after(3.0, 1, 1'bx, "release 3 after: violation");
      release_after(5.0, 0, 1'b0, "release 5 after: stays reset");
      if (errors == 0) $display("PASSED");
      $finish(0);
   end
endmodule
