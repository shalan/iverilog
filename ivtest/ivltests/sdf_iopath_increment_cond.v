// Check SDF back-annotation: INCREMENT adds to IOPATH delays, conditional paths included.
`timescale 1ns/1ps
`celldefine
module BUF2 (input A, input B, output Y, output Z);
  buf (Y, A); xor (Z, A, B);
  specify
    (A => Y) = (0.1, 0.2);
    if (B) (A => Z) = (0.1, 0.1);
    ifnone (A => Z) = (0.1, 0.1);
    (B => Z) = (0.1, 0.1);
  endspecify
endmodule
module TRI (input A, input EN, output Y);
  bufif1 (Y, A, EN);
  specify (A => Y) = (0.1, 0.1); (EN => Y) = (1, 2, 3, 4, 5, 6); endspecify
endmodule
`endcelldefine
module top(input a, b, en, output y1, z1, y2, z2, y3, z3, t1, y4, z4);
  BUF2 u1 (a, b, y1, z1);
  BUF2 u2 (a, b, y2, z2);
  BUF2 u3 (a, b, y3, z3);
  TRI  ut (a, en, t1);
  BUF2 u4 (a, b, y4, z4);
endmodule
module tb;
  reg a = 0, b = 0, en = 1;
  wire y1, z1, y2, z2, y3, z3, t1, y4, z4;
  top dut (a, b, en, y1, z1, y2, z2, y3, z3, t1, y4, z4);
  integer fails = 0;
  real t0;
  task chk(input real got, input real exp, input [8*40:1] what);
    if (got - t0 > exp - 0.0005 && got - t0 < exp + 0.0005) $display("PASS %0s %0.3f", what, got - t0);
    else begin fails = fails + 1; $display("FAIL %0s expected %0.3f got %0.3f", what, exp, got - t0); end
  endtask
  real ty1, tz1, ty2, tz2, ty3, tz3, tt1, ty4, tz4;
  always @(y1) ty1 = $realtime; always @(z1) tz1 = $realtime;
  always @(y2) ty2 = $realtime; always @(z2) tz2 = $realtime;
  always @(y3) ty3 = $realtime; always @(z3) tz3 = $realtime;
  always @(t1) tt1 = $realtime;
  always @(y4) ty4 = $realtime; always @(z4) tz4 = $realtime;
  initial begin
    $sdf_annotate("ivltests/sdf_iopath_increment_cond.sdf", dut);
    #20 t0 = $realtime; a = 1; #20;
    chk(ty1, 1.5, "u1 Y rise 1.0+0.5");
    chk(tz1, 4.0, "u1 Z ifnone 3+1 (B=0)");
    chk(ty2, 0.6, "u2 Y rise 0.1+0.5 (HDL + incr)");
    chk(ty3, 1.0, "u3 Y rise 2.0-1.0");
    chk(ty4, 1.5, "u4 wildcard +0.5 on abs 1.0");
    t0 = $realtime; a = 0; #20;
    chk(ty1, 2.25, "u1 Y fall 2.0+0.25");
    chk(ty2, 0.2, "u2 Y fall unchanged (null)");
    chk(ty3, 0.0, "u3 Y fall 2.0-5.0 clamps to 0");
    b = 1; #20 t0 = $realtime; a = 1; #20;
    chk(tz1, 2.5, "u1 Z COND B 2+0.5");
    // tristate: 6 values (1..6) + increment (10,20,30) -> 01=11 10=22 0z=33 z1=14 1z=35 z0=26
    t0 = $realtime; en = 0; #50; chk(tt1, 35.0, "1->z 5+30");
    t0 = $realtime; en = 1; #50; chk(tt1, 14.0, "z->1 4+10");
    a = 0; #50;
    t0 = $realtime; en = 0; #50; chk(tt1, 33.0, "0->z 3+30");
    t0 = $realtime; en = 1; #50; chk(tt1, 26.0, "z->0 6+20");
    if (fails) $display("FAILED %0d", fails); else $display("PASSED");
    $finish;
  end
endmodule
