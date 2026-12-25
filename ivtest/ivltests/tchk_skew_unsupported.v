// Check that event forms of $skew, $timeskew, $fullskew and $nochange that are
// not supported only cost the check, with a warning.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ns
module m(input a, input b, input en, input en2);
  reg n;
  integer t = 0;
  always @(n) t = t + 1;
  specify
    $skew(posedge a &&& (~en), posedge b, 5, n);
    $timeskew(posedge a &&& (en == 1'b0), posedge b, 5, n);
    $fullskew(posedge a &&& (en & en2), posedge b, 5, 5, n);
    $nochange(edge [01, 0x] a, b, 0, 0, n);
    $skew(posedge a, posedge b, 5, n);
  endspecify
endmodule
module tb;
  reg a = 0, b = 0;
  m u(a, b, 1'b0, 1'b0);
  initial begin
    #10 a = 1;
    #10 b = 1;
    #10 if (u.t === 1) $display("PASSED");
    else $display("FAILED: %0d violations, expected 1", u.t);
    $finish(0);
  end
endmodule
