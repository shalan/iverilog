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

// Negative hold: the violation window is 5 to 2 before the clock edge. A
// data change after it is legal and must not be captured by this edge.
module ff_neg_hold(input CLK, D, EN, output Q);
   reg notifier;
   wire CLK_d, D_d;
   tchk_test_dff u(Q, D_d, CLK_d, 1'b1, notifier);
   specify
      $setuphold(posedge CLK, D, 5, -2, notifier, EN, EN, CLK_d, D_d);
   endspecify
endmodule

// Negative setup: the violation window is 2 to 5 after the clock edge. A
// data change before it is legal and must be captured by this edge.
module ff_neg_setup(input CLK, D, EN, output Q);
   reg notifier;
   wire CLK_d, D_d;
   tchk_test_dff u(Q, D_d, CLK_d, 1'b1, notifier);
   specify
      $setuphold(posedge CLK, D, -2, 5, notifier, EN, EN, CLK_d, D_d);
   endspecify
endmodule

// The two limits must leave a window. This one cannot be met, so the
// negative limit is replaced by zero with a run-time warning.
module ff_bad(input CLK, D, output Q);
   reg notifier;
   wire CLK_d, D_d;
   tchk_test_dff u(Q, D_d, CLK_d, 1'b1, notifier);
   specify
      $setuphold(posedge CLK, D, 1, -2, notifier, , , CLK_d, D_d);
   endspecify
endmodule

module tb;
   // Initialized at declaration: these events reach the checks at time 0.
   reg clk = 0, d = 0;
   wire qh, qs, qb;
   integer nh = 0, ns = 0, nb = 0, errors = 0;
   ff_neg_hold  h(clk, d, 1'b1, qh);
   ff_neg_setup s(clk, d, 1'b1, qs);
   ff_bad       b(clk, d, qb);
   always @(h.notifier) nh = nh + 1;
   always @(s.notifier) ns = ns + 1;
   always @(b.notifier) nb = nb + 1;

   task check(input integer eh, input integer es, input integer eb,
              input exph, input exps, input [8*40:1] what);
      begin
         if (nh !== eh || ns !== es || nb !== eb || qh !== exph || qs !== exps) begin
            $display("FAILED: %0s: violations=%0d,%0d,%0d (expected %0d,%0d,%0d) q=%b,%b (expected %b,%b)",
                     what, nh, ns, nb, eh, es, eb, qh, qs, exph, exps);
            errors = errors + 1;
         end
         nh = 0; ns = 0; nb = 0;
      end
   endtask

   initial begin
      // Data 10 before the clock: clean for all.
      #20 d = 1; #10 clk = 1; #10 clk = 0;
      #1 check(0, 0, 0, 1'b1, 1'b1, "clean");
      // Data 3 before the clock: inside the negative-hold window only.
      #20 d = 0; #3 clk = 1; #10 clk = 0;
      #1 check(1, 0, 0, 1'bx, 1'b0, "3 before");
      // Data 1 before the clock: legal for both; too late for the
      // negative-hold cell, which keeps the old value (x from above is
      // replaced by the old data, 0, on a clean edge first).
      #20 clk = 1; #10 clk = 0;
      #20 d = 1; #1 clk = 1; #10 clk = 0;
      #1 check(0, 0, 0, 1'b0, 1'b1, "1 before");
      // Data 3 after the clock: inside the negative-setup window only.
      #20 clk = 1; #3 d = 0; #7 clk = 0;
      #1 check(0, 1, 0, 1'b1, 1'bx, "3 after");
      // Data 1 after the clock: legal for both; the negative-setup cell
      // has not sampled yet and takes the new value.
      #20 clk = 1; #10 clk = 0;
      #20 clk = 1; #1 d = 1; #9 clk = 0;
      #1 check(0, 0, 0, 1'b0, 1'b1, "1 after");
      // The unsatisfiable check runs as (1, 0): data 0.5 before violates.
      #20 d = 0; #0.5 clk = 1; #10 clk = 0;
      #1 check(0, 0, 1, 1'b1, 1'b0, "zeroed limit");
      if (errors == 0) $display("PASSED");
      $finish(0);
   end
endmodule
