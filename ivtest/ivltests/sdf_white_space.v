// Check that SDF files with DOS line ends, names with an m, and events and
// numbers that are split over lines and comments are read as written.
// SPDX-License-Identifier: GPL-2.0-or-later
`timescale 1ns/1ps
module mem_m(input m, input clkm, output m_out);
  reg r = 0;
  always @(m) r = m;
  assign m_out = r;
  specify
    (m => m_out) = (1);
    $setuphold(posedge clkm, m, 1, 1);
  endspecify
endmodule

module tb;
  reg a = 0, c = 0;
  wire y;
  realtime last = 0;
  integer fd;
  mem_m mm(a, c, y);
  always @(y) last = $realtime;

  initial begin
    fd = $fopen("work/sdf_white_space.sdf", "wb");
    $fwrite(fd, "(DELAYFILE%c\n(SDFVERSION \"3.0\")%c\n(TIMESCALE 1ns)%c\n", 13, 13, 13);
    $fwrite(fd, "(CELL (CELLTYPE \"mem_m\")%c\n (INSTANCE mm)%c\n", 13, 13);
    $fwrite(fd, " (DELAY%c\n(ABSOLUTE (IOPATH m%c\nm_out%c(3)/* or (4) */(5))))%c\n", 13, 13, 9, 13);
    $fwrite(fd, " (TIMINGCHECK (SETUPHOLD m (posedge%c\n // of clkm\n clkm)(7)%c\n(8)))", 13, 13);
    $fwrite(fd, "))%c\n", 13);
    $fclose(fd);
    $sdf_annotate("work/sdf_white_space.sdf", tb);
    #100 a = 1;
    #6 c = 1;                   // inside the annotated setup limit
    #50 if (last != 103.0) $display("FAILED: rise at %0.3f, expected 103", last);
    else begin
      a = 0;
      #50 if (last != 161.0) $display("FAILED: fall at %0.3f, expected 161", last);
      else $display("PASSED");
    end
    $finish(0);
  end
endmodule
