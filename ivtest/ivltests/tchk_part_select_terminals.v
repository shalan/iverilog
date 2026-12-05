// Indexed part selects as timing check terminals, on vectors declared
// in either direction. Only the selected bits are checked.
`timescale 1ns/1ps
module pcell(input clk, input [7:0] d, input [0:7] e);
  reg n_up, n_down, n_asc;
  specify
    $hold(posedge clk, d[4+:2], 1.0, n_up);     // d[5:4]
    $hold(posedge clk, d[3-:2], 1.0, n_down);   // d[3:2]
    $hold(posedge clk, e[2+:3], 1.0, n_asc);    // e[2:4]
  endspecify
endmodule

module tb;
  reg clk = 0;
  reg [7:0] d = 0;
  reg [0:7] e = 0;
  integer c_up = 0, c_down = 0, c_asc = 0, fails = 0, i;
  pcell u(clk, d, e);
  always @(u.n_up)   c_up = c_up + 1;
  always @(u.n_down) c_down = c_down + 1;
  always @(u.n_asc)  c_asc = c_asc + 1;

  task expect_counts(input integer index, up, down, asc);
    begin
      if (c_up !== up || c_down !== down || c_asc !== asc) begin
        $display("FAIL index %0d: up=%0d down=%0d asc=%0d, expected %0d %0d %0d",
                 index, c_up, c_down, c_asc, up, down, asc);
        fails = fails + 1;
      end
      c_up = 0; c_down = 0; c_asc = 0;
    end
  endtask

  initial begin
    // one bit of each vector changes 0.5 after the clock edge
    for (i = 0; i < 8; i = i + 1) begin
      #10 clk = 1; #0.5 d[i] = ~d[i]; e[i] = ~e[i]; #4.5 clk = 0;
      #5 expect_counts(i, i == 4 || i == 5, i == 2 || i == 3, i >= 2 && i <= 4);
    end
    // all bits at once: one violation per check
    #10 clk = 1; #0.5 d = ~d; e = ~e; #4.5 clk = 0;
    #5 expect_counts(8, 1, 1, 1);
    if (fails == 0) $display("PASSED"); else $display("FAILED %0d", fails);
    $finish;
  end
endmodule
