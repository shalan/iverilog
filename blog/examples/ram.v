`timescale 1ns/1ps
// A memory model in the style macro generators write: the address bus is a
// timing-check terminal as a whole.
module ram16x8 (input clk, input we, input [3:0] addr, input [7:0] din,
                output reg [7:0] dout);
  reg [7:0] mem [0:15];
  reg notifier;
  always @(posedge clk) begin
    if (we) mem[addr] <= din;
    dout <= mem[addr];
  end
  always @(notifier) dout <= 8'bx;
  specify
    $setup(addr, posedge clk, 0.2, notifier);
    $hold(posedge clk, addr, 0.1, notifier);
  endspecify
endmodule

module tb;
  reg clk = 0, we = 1; reg [3:0] addr = 4'd3; reg [7:0] din = 8'h5a;
  wire [7:0] dout;
  ram16x8 ram (clk, we, addr, din, dout);
  always #5 clk = ~clk;                 // rising edges at 5, 15, 25 ns
  always @(dout) $display("%7.3f ns  dout = %h", $realtime, dout);
  initial begin
    #8     we = 0;           // word 3 was written at 5 ns; read it back at 15
    #16.9  addr = 4'd12;     // 24.900 ns: 100 ps before the edge at 25,
    #5 $finish;              //            all four address bits change
  end
endmodule
