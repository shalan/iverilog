// Copyright (c) 2026 Jerry Zhong
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ps/1ps
module tb;
   reg clk, d, rn, note;
   wire dc, dd, dr;

   specify
      $setuphold(negedge clk, posedge d, 0, 0,,,, dc, dd);
      $setuphold(negedge clk, negedge d, 0, 0,,,, dc, dd);
      $recrem(posedge rn, negedge clk, 9, 18, note,,, dr, dc);
   endspecify

   initial begin
      clk=1; d=1; rn=0; note=0;
      #1;
      // A negative request that rounds to zero is a limit of zero. The
      // other one creates violations at gaps of 21 and 121 ps.
      $rrc_put("tb", 236, -0.4, "real");
      $rrc_watch("tb","setuphold","clk","negedge","d","posedge",
                 0,0,0,0,"",1'bx,0);
      $rrc_watch("tb","setuphold","clk","negedge","d","negedge",
                 0,0,0,0,"",1'bx,0);
      $rrc_watch("tb","recrem","rn","posedge","clk","negedge",
                 236,236,0,0,"note",1'b0,2,100,200);
      $rrc_start;
      #78 rn=1; #21 clk=0;
      #20 clk=1; rn=0;
      #80 clk=0; #6 rn=1;
      #10 $rrc_finish;
      $finish;
   end
endmodule
