// Vector, bit-select and part-select timing check terminals. A vector
// terminal is checked per bit, and bits that change in one time step
// give one violation and one notifier toggle. With -DSDF the limits
// are annotated per bit (d[1]) and for all bits (e).
`timescale 1ns/1ps
module vcell(input clk, input [3:0] d, input [0:1] e, output reg [3:0] q);
  reg n_setup, n_hold, n_sh, n_part;
  always @(posedge clk) q <= d;
  specify
    $setup(d, posedge clk, 1.0, n_setup);          // whole vector
    $hold(posedge clk, d[2], 0.5, n_hold);         // bit select
    $setuphold(posedge clk, e, 0.8, 0.3, n_sh);    // vector, [0:1] range
    $setup(d[1:0], negedge clk, 0.6, n_part);      // part select
  endspecify
endmodule

module tb;
  reg clk = 0;
  reg [3:0] d = 0;
  reg [0:1] e = 0;
  wire [3:0] q;
  integer c_setup = 0, c_hold = 0, c_sh = 0, c_part = 0, fails = 0;
  vcell u(clk, d, e, q);
  always @(u.n_setup) c_setup = c_setup + 1;
  always @(u.n_hold)  c_hold = c_hold + 1;
  always @(u.n_sh)    c_sh = c_sh + 1;
  always @(u.n_part)  c_part = c_part + 1;

  task expect_counts(input [8*40:1] what, input integer s, h, sh, p);
    begin
      #0.001;
      if (c_setup !== s || c_hold !== h || c_sh !== sh || c_part !== p) begin
        $display("FAIL %0s: setup=%0d hold=%0d setuphold=%0d part=%0d, expected %0d %0d %0d %0d",
                 what, c_setup, c_hold, c_sh, c_part, s, h, sh, p);
        fails = fails + 1;
      end else $display("PASS %0s", what);
      c_setup = 0; c_hold = 0; c_sh = 0; c_part = 0;
    end
  endtask

  // one clock pulse with the rising edge at t0+10 and the falling edge at t0+15
  task pulse; begin clk = 1; #5 clk = 0; end endtask

  initial begin
`ifdef SDF
    $sdf_annotate("ivltests/tchk_vector_terminals.sdf", u);
`endif
    #20;
    // all four bits change 0.5 before the edge: one violation, not four
    #9.5 d = 4'b1111; #0.5 pulse; #5 expect_counts("4 bits in setup window: 1 violation", `ifdef SDF 1 `else 1 `endif, 0, 0, 0);
    // d[2] changes 0.2 after the edge: hold on the selected bit only
    #9.999 clk = 1; #0.2 d[2] = 0; #4.8 clk = 0; #5 expect_counts("hold on d[2]", 0, 1, 0, 0);
    #9.999 clk = 1; #0.2 d[3] = 0; #4.8 clk = 0; #5 expect_counts("no hold check on d[3]", 0, 0, 0, 0);
    // e[1] changes 0.5 before the edge: inside the 0.8 setup window
    #9.499 e[1] = 1; #0.5 pulse; #5 expect_counts("setuphold on e[1]", 0, 0, 1, 0);
    #9.899 e[0] = 1; #0.1 clk = 1; #0.1 e[1] = 0; #4.9 clk = 0; #5
       expect_counts("setup on e[0] and hold on e[1]: two time steps", 0, 0, 2, 0);
    // part select d[1:0] against the falling edge
    #9.999 clk = 1; #4.7 d[0] = 0; #0.3 clk = 0; #5 expect_counts("part select d[1:0], bit 0", 0, 0, 0, 1);
    #9.999 clk = 1; #4.7 d[3] = 1; #0.3 clk = 0; #5 expect_counts("d[3] not in d[1:0]", 0, 0, 0, 0);
`ifdef SDF
    // SDF: SETUP d[1] = 3.0 (other bits keep 1.0); SETUPHOLD e (all bits) = 2.0/1.0
    #7.999 d[0] = 1; #2 pulse; #5 expect_counts("d[0] 2.0 before edge, limit still 1.0", 0, 0, 0, 0);
    #7.999 d[1] = 0; #2 pulse; #5 expect_counts("d[1] 2.0 before edge, SDF limit 3.0", 1, 0, 0, 0);
    #8.499 e = 2'b11; #1.5 pulse; #5 expect_counts("e 1.5 before edge, SDF limit 2.0 on all bits", 0, 0, 1, 0);
    #9.999 clk = 1; #0.7 e[0] = 0; #4.3 clk = 0; #5 expect_counts("e[0] 0.7 after edge, SDF hold 1.0", 0, 0, 1, 0);
`endif
    if (fails == 0) $display("PASSED"); else $display("FAILED %0d", fails);
    $finish;
  end
endmodule
