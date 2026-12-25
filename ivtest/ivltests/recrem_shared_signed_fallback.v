// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ps/1ps
module tb;
   reg clk, d, a, b, q, nr, nf, na, nb;
   wire dc, dd, da, db;
   reg release_tied;
   wire tied_q;
   // The formal clock and data pins name the same physical input, so the
   // negative HOLD cannot delay one against the other.
   tied_ff tied(b,b,release_tied,tied_q);
   time clock_time, data_time, release_time;
   always @(posedge dc or negedge da or negedge db)
     if (!da || !db) q <= 0; else q <= dd;
   always @(posedge dc) clock_time=$time;
   always @(dd) data_time=$time;
   always @(posedge da) release_time=$time;
   specify
      $setuphold(posedge clk, posedge d, 261,-43, nr,,, dc,dd);
      $setuphold(posedge clk, negedge d, 205, 45, nf,,, dc,dd);
      $recrem(posedge a,posedge clk,-1,176,na,,, da,dc);
      $recrem(posedge b,posedge clk,10,  8,nb,,, db,dc);
   endspecify
   initial begin
      clk=0; d=1; a=0; b=0; release_tied=0; nr=0; nf=0; na=0; nb=0;
      #1;
      $rrc_population("tb",4);
      $rrc_watch("tb","setuphold","clk","posedge","d","posedge",
                 261,261,-43,0,"nr",1'b0,0);
      $rrc_watch("tb","setuphold","clk","posedge","d","negedge",
                 205,205,45,45,"nf",1'b0,0);
      $rrc_watch("tb","recrem","a","posedge","clk","posedge",
                 -1,0,176,176,"na",1'b0,0);
      $rrc_watch("tb","recrem","b","posedge","clk","posedge",
                 10,10,8,8,"nb",1'b0,1,1002);
      $rrc_population("tb.tied",3);
      $rrc_watch("tb.tied","setuphold","clk","posedge","d","posedge",
                 261,261,-43,0,"nr",1'b0,0);
      $rrc_watch("tb.tied","setuphold","clk","posedge","d","negedge",
                 205,205,45,45,"nf",1'b0,0);
      $rrc_watch("tb.tied","recrem","a","posedge","clk","posedge",
                 -1,0,176,176,"na",1'b0,0);
      $rrc_start;
      // Both RR checks and the data checks agree on a clock that is delayed
      // by 2 ps. Control b is 5 ps early, which violates. Control a comes
      // 1 ps after the clock, just before the window, and releases q in time.
      #994 b=1;
      #1 release_tied=1;
      #4 clk=1;
      #1 a=1;
      #10;
      if (q !== 1'b1 || clock_time !== 1002 || data_time !== 46 ||
          release_time !== 1001) begin
         $display("FAILED Q/CLK/D/release=%b/%0d/%0d/%0d",
                  q,clock_time,data_time,release_time);
         $finish;
      end
      $rrc_finish;
      $finish(0);
   end
endmodule

module tied_ff(input clk,d,a,output reg q);
   reg nr,nf,na;
   wire dc,dd,da;
   initial begin nr=0; nf=0; na=0; end
   always @(posedge dc or negedge da)
     if (!da) q<=0; else q<=dd;
   specify
      $setuphold(posedge clk,posedge d,261,-43,nr,,,dc,dd);
      $setuphold(posedge clk,negedge d,205,45,nf,,,dc,dd);
      $recrem(posedge a,posedge clk,-1,176,na,,,da,dc);
   endspecify
endmodule
