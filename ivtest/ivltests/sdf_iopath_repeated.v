// An SDF file that gives the same unconditional IOPATH twice for one cell,
// as OpenSTA does for the two arcs of an XOR when the liberty has no
// sdf_cond: the second entry replaces the first on every path between the
// pins, and the annotator says so. COND entries keep the arcs apart.
`timescale 1ns/1ps
`celldefine
module xcell(input A, B, output X);
  xor (X, A, B);
  specify
    if (!B) (A +=> X) = (0.1, 0.1);
    if (B)  (A -=> X) = (0.1, 0.1);
    if (!A) (B +=> X) = (0.1, 0.1);
    if (A)  (B -=> X) = (0.1, 0.1);
  endspecify
endmodule
`endcelldefine

module top(input a, b, output x1, x2);
  xcell u1 (.A(a), .B(b), .X(x1));   // repeated plain IOPATH entries
  xcell u2 (.A(a), .B(b), .X(x2));   // COND entries
endmodule

module tb;
  reg a = 0, b = 0;
  wire x1, x2;
  real t0, t1, t2;
  integer fails = 0;
  top dut(a, b, x1, x2);
  always @(x1) t1 = $realtime - t0;
  always @(x2) t2 = $realtime - t0;

  task check(input [8*24:1] what, input real e1, e2);
    begin
      #10;
      if (t1 < e1 - 0.0005 || t1 > e1 + 0.0005 || t2 < e2 - 0.0005 || t2 > e2 + 0.0005) begin
        $display("FAIL %0s: u1 %0.3f (expected %0.3f), u2 %0.3f (expected %0.3f)",
                 what, t1, e1, t2, e2);
        fails = fails + 1;
      end
    end
  endtask

  initial begin
    $sdf_annotate("ivltests/sdf_iopath_repeated.sdf", dut);
    #10;
    // B = 0: the positive arc. u1 has the values of its last entry.
    t0 = $realtime; a = 1; check("A rises, B=0", 3.0, 1.0);
    t0 = $realtime; a = 0; check("A falls, B=0", 4.0, 2.0);
    // B = 1: the negative arc.
    b = 1; #10;
    t0 = $realtime; a = 1; check("A rises, B=1", 4.0, 4.0);
    t0 = $realtime; a = 0; check("A falls, B=1", 3.0, 3.0);
    if (fails == 0) $display("PASSED"); else $display("FAILED %0d", fails);
  end
endmodule
