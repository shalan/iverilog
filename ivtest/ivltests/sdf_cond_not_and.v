// Check SDF back-annotation: COND with !, ~, & and | matches the same specify condition.
`timescale 1ns/1ps
`celldefine
// conditions as cell libraries write them
module CND (input A, input B, input C, output Y1, Y2, Y3, Y4, Y5, Y6);
  buf (Y1, A), (Y2, A), (Y3, A), (Y4, A), (Y5, A), (Y6, A);
  specify
    if ((!B)) (A => Y1) = (0.1, 0.1);
    if ((B))  (A => Y1) = (0.2, 0.2);
    if ((B&!C)) (A => Y2) = (0.1, 0.1);
    if ((!B&!C)) (A => Y2) = (0.2, 0.2);
    if ((B&C)) (A => Y2) = (0.3, 0.3);
    if (~B) (A => Y3) = (0.1, 0.1);
    if (B && C) (A => Y4) = (0.1, 0.1);
    if (!(B | C)) (A => Y4) = (0.2, 0.2);
    if (B == 1'b1 && !C) (A => Y5) = (0.1, 0.1);
    if (B ^ C) (A => Y6) = (0.1, 0.1);
  endspecify
endmodule
`endcelldefine
module top(input a, b, c, output [5:0] k);
  CND u6 (a, b, c, k[0], k[1], k[2], k[3], k[4], k[5]);
endmodule
module tb;
  reg a = 0, b = 1, c = 0;
  wire [5:0] k;
  top dut (a, b, c, k);
  integer fails = 0, i;
  real t0, tk[0:5];
  task chk(input real got, input real exp, input [8*40:1] what);
    if (got - t0 > exp - 0.0005 && got - t0 < exp + 0.0005) $display("PASS %0s %0.3f", what, got - t0);
    else begin fails = fails + 1; $display("FAIL %0s expected %0.3f got %0.3f", what, exp, got - t0); end
  endtask
  genvar g;
  for (g = 0; g < 6; g = g + 1) begin : wk
    always @(k[g]) tk[g] = $realtime;
  end
  initial begin
    $sdf_annotate("ivltests/sdf_cond_not_and.sdf", dut);
    #20 t0 = $realtime; a = 1; #20;
    chk(tk[0], 2.0, "COND B (B=1)");
    chk(tk[1], 5.0, "COND B&!C");
    chk(tk[3], 0.0, "no active condition -> 0");
    chk(tk[4], 9.0, "COND B==1'b1&&!C");
    chk(tk[5], 0.1, "unsupported ^ keeps HDL delay");
    a = 0; #20;
    b = 0; #20 t0 = $realtime; a = 1; #20;
    chk(tk[0], 1.0, "COND !B");
    chk(tk[1], 6.0, "COND !B&!C written as ~B & ~C");
    chk(tk[2], 7.0, "COND !B against if (~B)");
    chk(tk[3], 8.0, "COND !(B|C)");
    b = 1; c = 1; a = 0; #20 t0 = $realtime; a = 1; #20;
    chk(tk[1], 4.0, "COND B&&C against if ((B&C))");
    chk(tk[3], 8.5, "COND B&C against if (B && C)");
    if (fails) $display("FAILED %0d", fails); else $display("PASSED");
    $finish;
  end
endmodule
