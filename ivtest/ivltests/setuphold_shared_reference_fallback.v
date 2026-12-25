// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ps/1ps
module tb;
   reg clk, d, q, rise_note, fall_note;
   wire dclk, dd;
   time clock_time;
   always @(posedge dclk) begin clock_time=$time; q <= dd; end
   specify
      $setuphold(posedge clk, posedge d, 0, 64, rise_note,,, dclk, dd);
      $setuphold(posedge clk, negedge d, -4, 236, fall_note,,, dclk, dd);
   endspecify
   initial begin
      clk=0; d=0; rise_note=0; fall_note=0;
      #1;
      $shc_population("tb",2);
      $shc_watch("tb","setuphold","clk","posedge","d","posedge",
                 0,0,64,64,"rise_note",1'b0,1,1005);
      $shc_watch("tb","setuphold","clk","posedge","d","negedge",
                 -4,0,236,236,"fall_note",1'b0,0);
      $shc_start;
      // The second declaration delays the reference to 1005, where it samples
      // 1. Both edges occur at 1000, in this order, so the first declaration
      // must still report its HOLD violation.
      #999 clk=1;
      #0 d=1;
      #100;
      if (clock_time !== 1005 || q !== 1'b1) begin
         $display("FAILED: clock at %0d, Q=%b", clock_time, q);
         $finish;
      end
      $shc_finish;
      $finish(0);
   end
endmodule
