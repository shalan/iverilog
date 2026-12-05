`timescale 1ns/1ps
module tb;
  reg clk = 0, d = 0, rst_n = 0;
  wire q;
  sky130_fd_sc_hd__dfrtp_1 ff (.CLK(clk), .D(d), .RESET_B(rst_n), .Q(q));

  always #5 clk = ~clk;                 // rising edges at 5, 15, 25, 35 ns
  always @(q) $display("%7.3f ns  q = %b", $realtime, q);

  initial begin
    $sdf_annotate("ff.sdf", ff);
    #1     rst_n = 1;
    #2     d = 1;     //  3.000 ns: 2 ns before the edge at 5, plenty of time
    #11.97 d = 0;     // 14.970 ns: 30 ps before the edge at 15
    #19.95 d = 1;     // 34.920 ns: 80 ps before the edge at 35
    #5 $finish;
  end
endmodule
