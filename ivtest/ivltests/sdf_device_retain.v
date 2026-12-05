// Check SDF back-annotation: DEVICE annotates the paths to an output or all paths; RETAIN is ignored.
`timescale 1ns/1ps
`celldefine
module G2 (input A, input B, output Y, output Z);
  and (Y, A, B); xor (Z, A, B);
  specify
    (A => Y) = (0.1, 0.1); (B => Y) = (0.1, 0.1);
    (A => Z) = (0.1, 0.1); (B => Z) = (0.1, 0.1);
  endspecify
endmodule
module NOPATH (input A, output Y);
  buf (Y, A);
endmodule
`endcelldefine
module top(input a, b, c, output [3:0] y, output [3:0] z, output n);
  G2 u1 (a, b, y[0], z[0]);
  G2 u2 (a, b, y[1], z[1]);
  G2 u3 (a, b, y[2], z[2]);
  G2 u4 (a, b, y[3], z[3]);
  NOPATH u5 (a, n);
endmodule
module tb;
  reg a = 0, b = 1, c = 0;
  wire [3:0] y, z; wire n;
  top dut (a, b, c, y, z, n);
  integer fails = 0, i;
  real t0, ty[0:3], tz[0:3];
  task chk(input real got, input real exp, input [8*40:1] what);
    if (got - t0 > exp - 0.0005 && got - t0 < exp + 0.0005) $display("PASS %0s %0.3f", what, got - t0);
    else begin fails = fails + 1; $display("FAIL %0s expected %0.3f got %0.3f", what, exp, got - t0); end
  endtask
  genvar g;
  for (g = 0; g < 4; g = g + 1) begin : w
    always @(y[g]) ty[g] = $realtime;
    always @(z[g]) tz[g] = $realtime;
  end
  initial begin
    $sdf_annotate("ivltests/sdf_device_retain.sdf", dut);
    #20 t0 = $realtime; a = 1; #20;
    chk(ty[0], 2.0, "u1 DEVICE Y rise");  chk(tz[0], 0.1, "u1 Z untouched");
    chk(ty[1], 3.0, "u2 DEVICE all Y");   chk(tz[1], 3.0, "u2 DEVICE all Z");
    chk(ty[2], 1.5, "u3 IOPATH 1 + DEVICE incr 0.5"); chk(tz[2], 0.6, "u3 Z 0.1+0.5");
    chk(ty[3], 4.0, "u4 RETAIN ignored, IOPATH 4");
    t0 = $realtime; a = 0; #20;
    chk(ty[0], 2.5, "u1 DEVICE Y fall");
    if (fails) $display("FAILED %0d", fails); else $display("PASSED");
    $finish;
  end
endmodule
