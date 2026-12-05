// $timeskew remain_active_flag, $nochange with negative offsets, and
// vector and bit-select terminals of $skew.
`timescale 1ns/1ps
module sk2(input clk1, clk2, en, we, input [1:0] a, input [1:0] b);
  reg n_ra, n_nra, n_ncn, n_vec, n_bit;
  specify
    // event based, remain active or not: matters when the condition goes false
    $timeskew(posedge clk1 &&& en, posedge clk2, 2.0, n_nra, 1, 0);
    $timeskew(posedge clk1 &&& en, posedge clk2, 2.0, n_ra, 1, 1);
    // negative offsets shrink the window: from 1 after the leading edge to 1 before the trailing edge
    $nochange(negedge we, a, -1.0, -1.0, n_ncn);
    // vector terminals
    $skew(posedge clk1, b, 2.0, n_vec);
    $skew(posedge clk1, negedge b[1], 2.0, n_bit);
  endspecify
endmodule

module tb;
  reg clk1 = 0, clk2 = 0, en = 1, we = 1;
  reg [1:0] a = 0, b = 0;
  integer c_ra = 0, c_nra = 0, c_ncn = 0, c_vec = 0, c_bit = 0, fails = 0;
  sk2 u(clk1, clk2, en, we, a, b);
  always @(u.n_ra)  c_ra = c_ra + 1;
  always @(u.n_nra) c_nra = c_nra + 1;
  always @(u.n_ncn) c_ncn = c_ncn + 1;
  always @(u.n_vec) c_vec = c_vec + 1;
  always @(u.n_bit) c_bit = c_bit + 1;

  task expect_counts(input [8*48:1] what, input integer ra, nra, ncn, vec, bsel);
    begin
      if (c_ra !== ra || c_nra !== nra || c_ncn !== ncn || c_vec !== vec || c_bit !== bsel) begin
        $display("FAIL %0s: ra=%0d nra=%0d ncn=%0d vec=%0d bit=%0d, expected %0d %0d %0d %0d %0d",
                 what, c_ra, c_nra, c_ncn, c_vec, c_bit, ra, nra, ncn, vec, bsel);
        fails = fails + 1;
      end else $display("PASS %0s", what);
      c_ra = 0; c_nra = 0; c_ncn = 0; c_vec = 0; c_bit = 0;
    end
  endtask

  initial begin
    // clk1 with the condition true, then a clk1 with the condition false,
    // then a late clk2.
    #100 clk1 = 1; #1 clk1 = 0; en = 0; #1 clk1 = 1; #8 clk2 = 1; #40 clk1 = 0; clk2 = 0;
    #10 expect_counts("conditioned reference, then unconditioned", 1, 0, 0, 0, 0);
    en = 1;
    // second late clk2 with no new clk1: only reported once per reference
    #40 clk1 = 1; #5 clk2 = 1; #5 clk2 = 0; #5 clk2 = 1; #35 clk1 = 0; clk2 = 0;
    #10 expect_counts("two late clk2 after one clk1", 2, 1, 0, 0, 0);

    // $nochange with negative offsets
    #40 we = 0; #0.5 a = 2'b01; #9 a = 2'b10; #0.5 we = 1;
    #10 expect_counts("a just inside both edges of we low", 0, 0, 0, 0, 0);
    #30 we = 0; #5 a = 2'b01; #5 we = 1;
    #10 expect_counts("a in the middle of we low", 0, 0, 1, 0, 0);

    // vector data: both bits change 5 after clk1, one violation
    #40 clk1 = 1; #5 b = 2'b11; #45 clk1 = 0;
    #10 expect_counts("b 5 after clk1", 0, 0, 0, 1, 0);
    #40 clk1 = 1; #5 b = 2'b01; #45 clk1 = 0;
    #10 expect_counts("b[1] falls 5 after clk1", 0, 0, 0, 1, 1);
    #40 clk1 = 1; #1 b = 2'b10; #49 clk1 = 0;
    #10 expect_counts("b 1 after clk1", 0, 0, 0, 0, 0);
    if (fails == 0) $display("PASSED"); else $display("FAILED %0d", fails);
    $finish;
  end
endmodule
