// Check SDF back-annotation: PATHPULSE, PATHPULSEPERCENT and (delay r e) set the pulse limits of a path.
`timescale 1ns/1ps
`celldefine
module BUFX (input A, output Y);
  buf (Y, A);
  specify (A => Y) = (1, 1); endspecify
endmodule
`endcelldefine
module top(input a, output [11:0] y);
  BUFX u0 (a, y[0]);   // default limits: pulse < delay rejected
  BUFX u1 (a, y[1]);   // PATHPULSE A Y (1) (2), delay 3
  BUFX u2 (a, y[2]);   // PATHPULSE (1): reject = error = 1
  BUFX u3 (a, y[3]);   // PATHPULSEPERCENT (25) (50) listed before IOPATH 4 -> 1 / 2
  BUFX u4 (a, y[4]);   // IOPATH ((3) (1) (2))
  BUFX u5 (a, y[5]);   // IOPATH ((3) (1)) : both limits 1
  BUFX u6 (a, y[6]);   // PATHPULSE for the whole cell, then a plain IOPATH replaces it
  BUFX u7 (a, y[7]);   // limits above the delay act as the delay
  BUFX u8 (a, y[8]);   // PATHPULSE, then IOPATH ((3) () ()) keeps the limits
  BUFX u9 (a, y[9]);   // PATHPULSEPERCENT (100), then PATHPULSE (1) (2)
  BUFX u10 (a, y[10]); // PATHPULSE (1) (2), then PATHPULSEPERCENT (100)
  BUFX u11 (a, y[11]); // PATHPULSE (1) (2), then an increment of the delay
endmodule
module tb;
  reg a = 0;
  wire [11:0] y;
  top dut (a, y);
  integer fails = 0, i;
  integer n1 [0:11], nx [0:11];
  genvar g;
  for (g = 0; g < 12; g = g + 1) begin : w
    always @(y[g]) begin
      if (y[g] === 1'b1) n1[g] = n1[g] + 1;
      if (y[g] === 1'bx) nx[g] = nx[g] + 1;
    end
  end
  // 'p' passes, 'x' shown as X, 'r' rejected
  task chk(input integer idx, input [7:0] exp, input [8*40:1] what);
    reg [7:0] got;
    begin
      got = n1[idx] ? "p" : nx[idx] ? "x" : "r";
      if (got == exp) $display("PASS %0s: %0s", what, got);
      else begin fails = fails + 1; $display("FAIL %0s: expected %0s got %0s", what, exp, got); end
    end
  endtask
  task pulse(input real width);
    begin
      for (i = 0; i < 12; i = i + 1) begin n1[i] = 0; nx[i] = 0; end
      a = 1; #(width) a = 0; #30;
    end
  endtask
  initial begin
    $sdf_annotate("ivltests/sdf_pathpulse.sdf", dut);
    #30;
    pulse(0.5);
    chk(0, "r", "default 0.5 < delay 3");
    chk(1, "r", "PATHPULSE 0.5 < reject 1");
    chk(2, "r", "PATHPULSE single 0.5 < 1");
    chk(3, "r", "PERCENT 0.5 < 1");
    chk(4, "r", "IOPATH triple 0.5 < 1");
    chk(7, "r", "big limits 0.5 < delay 3");
    pulse(1.5);
    chk(0, "r", "default 1.5 < delay 3");
    chk(1, "x", "PATHPULSE 1 <= 1.5 < 2");
    chk(2, "p", "PATHPULSE single 1.5 >= 1");
    chk(3, "x", "PERCENT of 4: 1 <= 1.5 < 2");
    chk(4, "x", "IOPATH triple 1 <= 1.5 < 2");
    chk(5, "p", "IOPATH pair 1.5 >= 1");
    chk(6, "r", "cell PATHPULSE replaced by IOPATH");
    chk(8, "x", "PATHPULSE kept by IOPATH with empty limits");
    chk(9, "x", "PATHPULSE after PERCENT");
    chk(10, "r", "PERCENT 100 after PATHPULSE");
    chk(11, "x", "PATHPULSE kept by INCREMENT");
    chk(7, "r", "big limits 1.5 < delay 3");
    pulse(2.5);
    chk(0, "r", "default 2.5 < delay 3");
    chk(1, "p", "PATHPULSE 2.5 >= 2");
    chk(3, "p", "PERCENT 2.5 >= 2");
    chk(4, "p", "IOPATH triple 2.5 >= 2");
    chk(6, "r", "cell PATHPULSE replaced, 2.5 < delay 3");
    chk(8, "p", "PATHPULSE kept, 2.5 >= 2");
    chk(9, "p", "PATHPULSE after PERCENT, 2.5 >= 2");
    chk(10, "r", "PERCENT 100 after PATHPULSE, 2.5 < 3");
    chk(11, "p", "PATHPULSE kept by INCREMENT, 2.5 >= 2");
    chk(7, "r", "big limits 2.5 < delay 3");
    pulse(3.5);
    chk(0, "p", "default 3.5 >= delay 3");
    chk(6, "p", "default limits again, 3.5 >= delay 3");
    chk(10, "p", "PERCENT 100, 3.5 >= delay 3");
    chk(7, "p", "big limits 3.5 >= delay 3");
    if (fails) $display("FAILED %0d", fails); else $display("PASSED");
    $finish;
  end
endmodule
