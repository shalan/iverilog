`timescale 1ns/1ps
module tb;
  reg a = 0, b = 0, c = 0, d = 0, s0 = 0, s1 = 0, te = 0;
  wire [9:0] y; wire z1, z2;
  arcs dut(a, b, c, d, s0, s1, te, y, z1, z2);
  real t0, t[0:11];
  genvar g;
  generate for (g = 0; g < 10; g = g + 1) begin : m
    always @(y[g]) t[g] = $realtime - t0;
  end endgenerate
  always @(z1) t[10] = $realtime - t0;
  always @(z2) t[11] = $realtime - t0;
  task show(input [8*40:1] what, input integer i);
    $display("%0s: %0.3f", what, t[i]);
  endtask
  initial begin
    $sdf_annotate(`SDFFILE, dut);
    #10;
    // xor2 A->X: B=0 is the positive arc, B=1 the negative arc
    b = 0; #10 t0 = $realtime; a = 1; #5 show("xor  A^ B=0 (pos rise)", 0);
    t0 = $realtime; a = 0; #5 show("xor  Av B=0 (pos fall)", 0);
    b = 1; #10 t0 = $realtime; a = 1; #5 show("xor  A^ B=1 (neg fall)", 0);
    t0 = $realtime; a = 0; #5 show("xor  Av B=1 (neg rise)", 0);
    // xnor2 A->Y
    b = 0; #10 t0 = $realtime; a = 1; #5 show("xnor A^ B=0 (neg fall)", 1);
    t0 = $realtime; a = 0; #5 show("xnor Av B=0 (neg rise)", 1);
    b = 1; #10 t0 = $realtime; a = 1; #5 show("xnor A^ B=1 (pos rise)", 1);
    t0 = $realtime; a = 0; #5 show("xnor Av B=1 (pos fall)", 1);
    // fa A->SUM with B=0 CIN=0: positive
    b = 0; c = 0; #10 t0 = $realtime; a = 1; #5 show("fa   A^ B=0 CIN=0 (pos rise)", 6);
    t0 = $realtime; a = 0; #5 show("fa   Av B=0 CIN=0 (pos fall)", 6);
    c = 1; #10 t0 = $realtime; a = 1; #5 show("fa   A^ B=0 CIN=1 (neg fall)", 6);
    t0 = $realtime; a = 0; #5 show("fa   Av B=0 CIN=1 (neg rise)", 6);
    // mux2 S->X: A0=0 A1=1 positive, A0=1 A1=0 negative
    a = 0; b = 1; #10 t0 = $realtime; s0 = 1; #5 show("mux2 S^ A0=0 A1=1 (pos rise)", 3);
    t0 = $realtime; s0 = 0; #5 show("mux2 Sv A0=0 A1=1 (pos fall)", 3);
    a = 1; b = 0; #10 t0 = $realtime; s0 = 1; #5 show("mux2 S^ A0=1 A1=0 (neg fall)", 3);
    t0 = $realtime; s0 = 0; #5 show("mux2 Sv A0=1 A1=0 (neg rise)", 3);
    // tristate: ebufn is enabled by TE_B low
    a = 1; te = 0; #10 t0 = $realtime; te = 1; #5 show("ebufn TE_B^ A=1 (1->z)", 10);
    t0 = $realtime; te = 0; #5 show("ebufn TE_Bv A=1 (z->1)", 10);
    a = 0; #10 t0 = $realtime; te = 1; #5 show("ebufn TE_B^ A=0 (0->z)", 10);
    t0 = $realtime; te = 0; #5 show("ebufn TE_Bv A=0 (z->0)", 10);
    $finish;
  end
endmodule
