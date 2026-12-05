// A bus that is driven one bit at a time by module instances, as in a
// gate-level netlist, and read through bit and part selects. Its value
// travels as a strength vector; the selects must see the same bits as
// the whole bus, including Z from a bit that is not driven and the
// value a pull-up gives it.
`timescale 1ns/1ps
module tdrv(input a, en, output y);
  assign y = en ? a : 1'bz;
endmodule

module rd1(input d, output q);
  assign q = d;
endmodule

module rd4(input [3:0] d, output [3:0] q);
  assign q = d;
endmodule

module tb;
  reg [79:0] a = 0, en = 0;
  wire [79:0] bus;       // wider than a machine word
  wire [7:0] pulled;
  wire [79:0] bits;
  wire [3:0] mid, top;
  wire [7:0] pulled_bits;
  integer i, k, fails = 0;
  reg [79:0] want;

  genvar g;
  generate
    for (g = 0; g < 80; g = g + 1) begin : d
      tdrv u (a[g], en[g], bus[g]);
      rd1  r (bus[g], bits[g]);
    end
    for (g = 0; g < 8; g = g + 1) begin : p
      tdrv u (a[g], en[g], pulled[g]);
      rd1  r (pulled[g], pulled_bits[g]);
    end
  endgenerate
  pullup (pulled[2]);
  pulldown (pulled[5]);
  rd4 m (bus[66:63], mid);
  rd4 t (bus[79:76], top);

  initial begin
    for (i = 0; i < 200; i = i + 1) begin
      a = {$random, $random, $random};
      en = {$random, $random, $random};
      if (i == 0) en = 0;
      if (i == 1) en = {80{1'b1}};
      #1;
      for (k = 0; k < 80; k = k + 1) want[k] = en[k] ? a[k] : 1'bz;
      if (bus !== want || bits !== want || mid !== want[66:63] || top !== want[79:76]) begin
        $display("FAIL %0d: bus=%b bits=%b mid=%b top=%b", i, bus, bits, mid, top);
        fails = fails + 1;
      end
      if (pulled_bits[2] !== (en[2] ? a[2] : 1'b1) || pulled_bits[5] !== (en[5] ? a[5] : 1'b0)
          || pulled_bits[0] !== (en[0] ? a[0] : 1'bz)) begin
        $display("FAIL %0d: pulled=%b", i, pulled_bits);
        fails = fails + 1;
      end
    end
    if (fails == 0) $display("PASSED"); else $display("FAILED %0d", fails);
  end
endmodule
