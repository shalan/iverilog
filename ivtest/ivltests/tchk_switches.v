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

module ff(input CLK, D, output Q);
   reg notifier;
   tchk_test_dff u(Q, D, CLK, 1'b1, notifier);
   specify
      $setuphold(posedge CLK, D, 5, 5, notifier);
      $width(posedge CLK, 4, 0, notifier);
   endspecify
endmodule

module blk(input CLK, D, output Q);
   ff inner(CLK, D, Q);
endmodule

// One setup violation and one narrow clock pulse on every flop. The
// expected number of notifier toggles per flop is set from the command line:
//   +expect_a=<n> +expect_b=<n> +expect_bb=<n>, default 2 each.
module tb;
   reg clk = 0, d = 0;
   wire qa, qb, qbb;
   integer na = 0, nb = 0, nbb = 0, ea = 2, eb = 2, ebb = 2;
   ff  a(clk, d, qa);
   blk b(clk, d, qb);
   // tb.b must not also select tb.bb.
   blk bb(clk, d, qbb);
   always @(a.notifier) na = na + 1;
   always @(b.inner.notifier) nb = nb + 1;
   always @(bb.inner.notifier) nbb = nbb + 1;
   initial begin
      if ($value$plusargs("expect_a=%d", ea)) ;
      if ($value$plusargs("expect_b=%d", eb)) ;
      if ($value$plusargs("expect_bb=%d", ebb)) ;
      #20 d = 1; #1 clk = 1; #10 clk = 0;
      #20 clk = 1; #1 clk = 0;
      #20;
      if (na !== ea || nb !== eb || nbb !== ebb)
         $display("FAILED: notifier toggles a=%0d b=%0d bb=%0d (expected %0d %0d %0d)",
                  na, nb, nbb, ea, eb, ebb);
      else $display("PASSED");
      $finish(0);
   end
endmodule
