// Check timing checks on a cell whose clock or data is delayed to meet a
// negative limit: every check has to use the times at the cell terminals.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ns

// The negative setup limit delays CLK by 5, the other checks watch CLK too.
module ff_raw(input CLK, D, RN, output reg Q);
  wire dCLK, dD;
  reg n, nw, np, ns, nh, nr;
  integer w = 0, p = 0, s = 0, h = 0, r = 0;
  always @(posedge dCLK) Q <= dD;
  always @(nw) begin w = w + 1; Q = 1'bx; end
  always @(np) p = p + 1;
  always @(ns) s = s + 1;
  always @(nh) h = h + 1;
  always @(nr) r = r + 1;
  specify
    $setuphold(posedge CLK, D, -4, 8, n, , , dCLK, dD);
    $width(posedge CLK, 3, 0, nw);
    $period(posedge CLK, 10, np);
    $setup(RN, posedge CLK, 2, ns);
    $hold(posedge CLK, RN, 2, nh);
    $recovery(posedge RN, posedge CLK, 4, nr);
  endspecify
endmodule

// The falling check delays D by 3. Data that just meets the setup limit of the
// rising one then arrives a single tick before the clock.
module ff_limit(input C, D, output reg Q);
  wire dC, dD;
  reg n;
  integer t = 0;
  always @(posedge dC) Q <= dD;
  always @(n) begin t = t + 1; Q = 1'bx; end
  specify
    $setuphold(posedge C, posedge D, 4, 5, n, , , dC, dD);
    $setuphold(posedge C, negedge D, 8, -2, n, , , dC, dD);
  endspecify
endmodule

// SE has two zero limits. It has to stay aligned with the delayed clock.
module ff_zero(input CLK, D, SE, output reg Q);
  wire dCLK, dD, dSE;
  reg n;
  always @(posedge dCLK) Q <= dSE ? 1'b1 : dD;
  specify
    $setuphold(posedge CLK, D, -4, 8, n, , , dCLK, dD);
    $setuphold(posedge CLK, SE, 0, 0, n, , , dCLK, dSE);
  endspecify
endmodule

// A cannot be met at all, which must not cost B its negative limit.
module ff_apart(input C, A, B);
  wire dC, dA, dB;
  reg na, nb;
  integer t = 0;
  always @(nb) t = t + 1;
  specify
    $setuphold(posedge C, A, 1, -2, na, , , dC, dA);
    $setuphold(posedge C, B, 20, -9, nb, , , dC, dB);
  endspecify
endmodule

// The same check without and with a sibling that delays the clock.
module ff_plain(input C, D);
  reg n;
  integer t = 0;
  always @(n) t = t + 1;
  specify $setuphold(posedge C, posedge D, 0, 6, n); endspecify
endmodule
module ff_sibling(input C, D);
  reg n;
  integer t = 0;
  always @(n) t = t + 1;
  specify
    $setuphold(posedge C, posedge D, 0, 6, n);
    $setuphold(posedge C, negedge D, -2, 6);
  endspecify
endmodule

// The delay of C is annotated away while an edge of C is on its way.
module ff_late(input C, D);
  wire dC, dD;
  reg n;
  integer t = 0;
  always @(n) t = t + 1;
  specify $setuphold(posedge C, D, -3, 8, n, , , dC, dD); endspecify
endmodule

module tb;
  reg c1 = 0, d1 = 0, rn = 0, c2 = 0, d2 = 0, c3 = 0, d3 = 0, se = 0;
  reg c4 = 0, a4 = 0, b4 = 0, c5 = 0, d5 = 0, c6 = 0, d6 = 0;
  wire q1, q2, q3;
  integer fails = 0;
  ff_raw u1(c1, d1, rn, q1);
  ff_limit u2(c2, d2, q2);
  ff_zero u3(c3, d3, se, q3);
  ff_apart u4(c4, a4, b4);
  ff_plain u5(c5, d5);
  ff_sibling u6(c5, d5);
  ff_late u7(c6, d6);

  task check(input integer got, input integer expected, input [8*40:1] what);
    if (got !== expected) begin
      $display("FAILED %0s: %0d, expected %0d", what, got, expected);
      fails = fails + 1;
    end
  endtask

  initial begin
    #20 d1 = 1; rn = 1;
    #20 c1 = 1;
    #10 c1 = 0;
    #20 c1 = 1;
    #2 c1 = 0;                  // high for 2, the limit is 3
    #6 check(u1.w, 1, "width"); // reported when the end arrives, 5 later
    check(q1 === 1'bx, 1, "Q after the narrow pulse");
    c1 = 1;                     // 8 after the last rising edge, the limit is 10
    #1 rn = 0;                  // 1 after the clock, the limit is 2
    #8 check(u1.p, 1, "period");
    check(u1.h, 1, "hold");
    c1 = 0;
    #20 rn = 1;
    #1 c1 = 1;                  // 1 after RN, the limits are 2 and 4
    #10 check(u1.s, 1, "setup");
    check(u1.r, 1, "recovery");
    check(u1.w, 1, "width at the end");
  end

  initial begin
    #50 d2 = 1;
    #4 c2 = 1;                  // exactly the setup limit
    #20 check(u2.t, 0, "limit met exactly");
    check(q2 === 1'b1, 1, "Q with the limit met exactly");
  end

  initial begin
    #40 c3 = 1;
    #2 se = 1;                  // after the edge, so not sampled
    #20 check(q3 === 1'b0, 1, "Q with SE after the edge");
  end

  initial begin
    #50 b4 = 1;
    #5 c4 = 1;                  // before the window of B
    #20 check(u4.t, 0, "limit of B kept");
  end

  initial begin
    #20 c5 = 1; d5 = 1;
    #10 check(u5.t, 1, "simultaneous, plain");
    check(u6.t, 1, "simultaneous, with sibling");
  end

  initial begin
    #20 c6 = 1;
    #20 c6 = 0;
    #2 $sdf_annotate("ivltests/tchk_shifted_terminals.sdf", tb);
    #40 d6 = 1;
    #2 c6 = 1;                  // the setup limit is 5 now
    #10 check(u7.t, 1, "setup after the annotation");
    c6 = 0;
    #20 d6 = 0;
    #2 c6 = 1;
    #10 check(u7.t, 2, "setup at the next edge");
    if (fails == 0) $display("PASSED");
    $finish(0);
  end
endmodule
