`timescale 1ns/1ps
// Asked of the simulator before every run: does it apply a $setuphold with
// conditions, delayed signals and a negative hold limit, as the flops of a
// cell library declare it? D changes 0.3 before the clock, inside the window
// from 0.5 to 0.1 before it, so Q must go to X.
module simcheck_ff (input CLK, input D, output reg Q);
  wire CLK_d, D_d;
  wire en = 1'b1;
  reg notifier;
  always @(posedge CLK_d) Q <= D_d;
  always @(notifier) Q <= 1'bx;
  specify
    $setuphold(posedge CLK, D, 0.5, -0.1, notifier, en, en, CLK_d, D_d);
  endspecify
endmodule

module simcheck;
  reg clk = 0, d = 0;
  wire q;
  simcheck_ff u (clk, d, q);
  initial begin
    #10 d = 1;
    #0.3 clk = 1;
    #5 if (q === 1'bx) $display("SIMULATOR OK");
    $finish;
  end
endmodule
