// Check SDF back-annotation: PORT delays an input port and combines with INTERCONNECT.
`timescale 1ns/1ps
`celldefine
module BUFX (input A, output Y);
  buf (Y, A);
  specify (A => Y) = (1, 1); endspecify
endmodule
module AND2 (input A, input B, output Y);
  and (Y, A, B);
  specify (A => Y) = (1, 1); (B => Y) = (1, 1); endspecify
endmodule
module VEC (input [1:0] A, output Y);
  assign Y = ^A;
endmodule
`endcelldefine
module top(input a, b, output [9:0] y);
  wire n1, n2;
  BUFX u0 (a, y[0]);          // PORT absolute, rise/fall
  BUFX u1 (a, y[1]);          // PORT absolute + increment
  BUFX d1 (a, n1);
  BUFX u2 (n1, y[2]);         // INTERCONNECT then PORT absolute: PORT replaces
  BUFX u3 (n1, y[3]);         // PORT then INTERCONNECT absolute: INTERCONNECT replaces
  BUFX u4 (n1, y[4]);         // INTERCONNECT then PORT increment: sum
  BUFX u5 (n1, y[5]);         // PORT then INTERCONNECT increment: sum
  AND2 u6 (a, b, y[6]);       // PORT on one input of two
  BUFX u7 (a, y[7]);          // annotated from the parent with a hierarchical name
  VEC  u8 ({a, b}, y[8]);     // vector port: refused
  BUFX u9 (n1, y[9]);         // PORT then a smaller INTERCONNECT: INTERCONNECT replaces
endmodule
module tb;
  reg a = 0, b = 1;
  wire [9:0] y;
  top dut (a, b, y);
  integer fails = 0;
  real t0, ty[0:9];
  task chk(input integer i, input real exp, input [8*48:1] what);
    if (ty[i] - t0 > exp - 0.0005 && ty[i] - t0 < exp + 0.0005) $display("PASS %0s %0.3f", what, ty[i] - t0);
    else begin fails = fails + 1; $display("FAIL %0s expected %0.3f got %0.3f", what, exp, ty[i] - t0); end
  endtask
  genvar g;
  for (g = 0; g < 10; g = g + 1) begin : w
    always @(y[g]) ty[g] = $realtime;
  end
  real tA0; always @(dut.u0.A) tA0 = $realtime;
  integer glitch = 0; always @(y[0]) glitch = glitch + 1;
  initial begin
    $sdf_annotate("ivltests/sdf_port.sdf", dut);
    #30 t0 = $realtime; a = 1; #30;
    chk(0, 1.7, "PORT 0.7 + IOPATH 1");
    if (tA0 - t0 > 0.6995 && tA0 - t0 < 0.7005) $display("PASS port signal shows the delayed value");
    else begin fails = fails + 1; $display("FAIL port signal changed at %0.3f", tA0 - t0); end
    chk(1, 1.5, "PORT 0.2 abs + 0.3 incr");
    chk(2, 2.0 + 0.4, "INTERCONNECT 0.9 replaced by PORT 0.4");   // d1 path 1 + port + 1
    chk(3, 2.0 + 0.9, "PORT 0.4 replaced by INTERCONNECT 0.9");
    chk(4, 2.0 + 1.3, "INTERCONNECT 0.9 + PORT increment 0.4");
    chk(5, 2.0 + 1.3, "PORT 0.4 + INTERCONNECT increment 0.9");
    chk(6, 1.6, "PORT on AND2.A");
    chk(7, 1.25, "PORT with hierarchical name");
    chk(9, 2.0 + 0.1, "PORT 0.4 replaced by INTERCONNECT 0.1");
    t0 = $realtime; a = 0; #30;
    chk(0, 1.3, "PORT fall 0.3 + IOPATH 1");
    t0 = $realtime; b = 0; #5 b = 1; #30;
    // a pulse shorter than the port delay is filtered like any inertial delay
    glitch = 0; a = 1; #0.5 a = 0; #30;
    if (glitch == 0) $display("PASS 0.5 pulse into PORT 0.7 filtered");
    else begin fails = fails + 1; $display("FAIL short pulse passed the port delay"); end
    if (fails) $display("FAILED %0d", fails); else $display("PASSED");
    $finish;
  end
endmodule
