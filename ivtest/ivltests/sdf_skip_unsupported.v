// Check SDF back-annotation: unsupported and malformed entries are skipped one at a time.
`timescale 1ns/1ps
`celldefine
// ports and an instance named like SDF keywords
module KW (input width, input date, output hold, output period);
  buf (hold, width); buf (period, date);
  specify (width => hold) = (1, 1); (date => period) = (1, 1); endspecify
endmodule
module FF (input CLK, input D, output Q);
  reg ntf, q; assign Q = q;
  always @(posedge CLK) q <= D;
  specify
    (posedge CLK => (Q +: D)) = (1, 1);
    $setuphold(posedge CLK, D, 0.1, 0.1, ntf);
    $width(posedge CLK, 0.1, 0, ntf);
  endspecify
endmodule
`endcelldefine
module top(input a, clk, output [5:0] y);
  KW delay (a, a, y[0], y[1]);
  KW u1 (a, a, y[2], y[3]);
  FF u2 (clk, a, y[4]);
  KW u3 (a, a, y[5], );
endmodule
module tb;
  reg a = 0, clk = 0;
  wire [5:0] y;
  top dut (a, clk, y);
  integer fails = 0;
  real t0, ty[0:5];
  integer nv = 0;
  always @(dut.u2.ntf) nv = nv + 1;
  task chk(input integer i, input real exp, input [8*48:1] what);
    if (ty[i] - t0 > exp - 0.0005 && ty[i] - t0 < exp + 0.0005) $display("PASS %0s %0.3f", what, ty[i] - t0);
    else begin fails = fails + 1; $display("FAIL %0s expected %0.3f got %0.3f", what, exp, ty[i] - t0); end
  endtask
  genvar g;
  for (g = 0; g < 6; g = g + 1) begin : w
    always @(y[g]) ty[g] = $realtime;
  end
  initial begin
    $sdf_annotate("ivltests/sdf_skip_unsupported.sdf", dut);
    #30 t0 = $realtime; a = 1; #30;
    chk(0, 2.0, "instance 'delay', port 'width' -> 'hold'");
    chk(1, 3.0, "port 'date' -> 'period'");
    chk(2, 4.0, "entry after unknown and malformed ones");
    chk(3, 5.0, "entry after a malformed entry with nested parens");
    chk(5, 6.0, "cell after a malformed cell");
    // setup limit 2.0 from the SETUPHOLD that follows the skipped checks
    a = 0; #1 clk = 1; #5 clk = 0; #20;
    if (nv == 1) $display("PASS SETUPHOLD after skipped timing checks");
    else begin fails = fails + 1; $display("FAIL violations %0d", nv); end
    if (fails) $display("FAILED %0d", fails); else $display("PASSED");
    $finish;
  end
endmodule
