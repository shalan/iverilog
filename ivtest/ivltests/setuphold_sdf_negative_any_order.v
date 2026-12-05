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

module ff(input CLK, D, RESET_B, output Q);
   reg notifier;
   wire CLK_d, D_d, RESET_B_d;
   wire cond0 = RESET_B_d === 1'b1;
   tchk_test_dff u(Q, D_d, CLK_d, RESET_B_d, notifier);
   specify
      $recrem(posedge RESET_B, posedge CLK, 0, 0, notifier, , , RESET_B_d, CLK_d);
      $setuphold(posedge CLK, posedge D, 0, 0, notifier, cond0, cond0, CLK_d, D_d);
      $setuphold(posedge CLK, negedge D, 0, 0, notifier, cond0, cond0, CLK_d, D_d);
   endspecify
endmodule

// The negative limits arrive as separate entries, HOLD and RECOVERY before
// SETUP and REMOVAL, after the terminals have already seen time-0 events.
module tb;
   reg clk = 0, d = 0, rb = 1;
   wire q;
   integer hits = 0, errors = 0;
   ff dut(clk, d, rb, q);
   always @(dut.notifier) hits = hits + 1;

   task check(input integer n, input expq, input [8*40:1] what);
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
      #1 $sdf_annotate("ivltests/setuphold_sdf_negative_any_order.sdf", dut);
      #20 d = 1; #10 clk = 1; #10 clk = 0;
      #1 check(0, 1'b1, "clean");
      // 3 before the clock: inside the window 5..2 before.
      #20 d = 0; #3 clk = 1; #10 clk = 0;
      #1 check(1, 1'bx, "3 before");
      #20 clk = 1; #10 clk = 0;
      #1 check(0, 1'b0, "clean");
      // 1 before the clock: legal, and too late for this edge.
      #20 d = 1; #1 clk = 1; #10 clk = 0;
      #1 check(0, 1'b0, "1 before");
      // Reset release 1 after the clock is legal with RECOVERY -2 and the
      // edge captures; 3 after is inside the window 2..4.
      #20 rb = 0; #20 clk = 1; #1 rb = 1; #9 clk = 0;
      #1 check(0, 1'b1, "release 1 after");
      #20 rb = 0; #20 clk = 1; #3 rb = 1; #7 clk = 0;
      #1 check(1, 1'bx, "release 3 after");
      if (errors == 0) $display("PASSED");
      $finish(0);
   end
endmodule
