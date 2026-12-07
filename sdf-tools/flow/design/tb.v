`ifndef PERIOD
`define PERIOD 10
`endif
`timescale 1ns/1ps
// Runs the RTL and the gate-level netlist side by side on random inputs and
// compares their outputs at every clock edge. The Makefile defines PERIOD,
// and SDF and SDFFILE for a run with timing.
module tb;
  reg clk = 0, rst_n = 0;
  reg [7:0] a = 0, b = 0;
  reg [1:0] op = 0;
  wire [7:0] y_rtl, y_gl;

  dut    rtl (.clk(clk), .rst_n(rst_n), .a(a), .b(b), .op(op), .y(y_rtl));
  dut_gl gl  (.clk(clk), .rst_n(rst_n), .a(a), .b(b), .op(op), .y(y_gl));

  real period = `PERIOD;
  integer i, mismatches = 0;

  always #(period/2.0) clk = ~clk;
  always @(posedge clk)
    if (rst_n && y_gl !== y_rtl) mismatches = mismatches + 1;

  initial begin
`ifdef SDF
    $sdf_annotate(`SDFFILE, gl);
`endif
    #(3*period) rst_n = 1;
    for (i = 0; i < 2000; i = i + 1) begin
      @(negedge clk); a = $random; b = $random; op = $random;
    end
    $display("period=%0.2f ns, %0d cycles, %0d mismatches against RTL",
             period, i, mismatches);
    if (mismatches == 0) $display("TEST PASSED");
    else                 $display("TEST FAILED");
    $finish;
  end
endmodule
