// A path condition may compare with a plain 0 or 1. It is the same condition
// as the one with 1'b0 or 1'b1, in the design and in the SDF file.
`timescale 1ns/1ps
module plain(input A, B, C, output X);
   xor (X, A, B, C);
   specify
      if (B==0 & C==0) (A => X) = (1, 1);
      if (B==1 & C==0) (A => X) = (1, 1);
      if (B===0 & C==1) (A => X) = (1, 1);
      if (B==32'd1 & C==1) (A => X) = (1, 1);	// not one of these forms
   endspecify
endmodule

module sized(input A, B, C, output X);
   xor (X, A, B, C);
   specify
      if (B==1'b0 & C==1'b0) (A => X) = (1, 1);
      if (B==1'b1 & C==1'b0) (A => X) = (1, 1);
      if (B===1'b0 & C==1'b1) (A => X) = (1, 1);
      if (B==1'b1 & C==1'b1) (A => X) = (1, 1);
   endspecify
endmodule

module top;
   reg a, b, c, passed;
   wire x, y;
   realtime start, dx, dy;
   integer i;

   plain u (a, b, c, x);
   sized v (a, b, c, y);
   always @(x) dx = $realtime - start;
   always @(y) dy = $realtime - start;

   task check(input real wx, wy);
      begin
         a = ~a; start = $realtime;
         #20;
         if (dx != wx || dy != wy) begin
            $display("FAILED: B=%b C=%b delays %0.3f %0.3f, expected %0.3f %0.3f",
                     b, c, dx, dy, wx, wy);
            passed = 0;
         end
      end
   endtask

   initial begin
      $sdf_annotate("ivltests/sdf_cond_plain_constants.sdf", top);
      passed = 1; a = 0; b = 0; c = 0;
      #20 check(2, 2);
      b = 1; #20 check(3, 3);
      b = 0; c = 1; #20 check(4, 4);
      b = 1; #20 check(1, 5);
      if (passed) $display("PASSED");
      $finish(0);
   end
endmodule
