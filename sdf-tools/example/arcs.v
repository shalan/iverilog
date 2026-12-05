module arcs(input a, b, c, d, s0, s1, te, output [9:0] y, output z1, z2);
  sky130_fd_sc_hd__xor2_1   u_xor  (.A(a), .B(b), .X(y[0]));
  sky130_fd_sc_hd__xnor2_1  u_xnor (.A(a), .B(b), .Y(y[1]));
  sky130_fd_sc_hd__xnor3_1  u_xnor3(.A(a), .B(b), .C(c), .X(y[2]));
  sky130_fd_sc_hd__mux2_1   u_mux2 (.A0(a), .A1(b), .S(s0), .X(y[3]));
  sky130_fd_sc_hd__mux2i_1  u_mux2i(.A0(a), .A1(b), .S(s0), .Y(y[4]));
  sky130_fd_sc_hd__mux4_1   u_mux4 (.A0(a), .A1(b), .A2(c), .A3(d), .S0(s0), .S1(s1), .X(y[5]));
  sky130_fd_sc_hd__fa_1     u_fa   (.A(a), .B(b), .CIN(c), .SUM(y[6]), .COUT(y[7]));
  sky130_fd_sc_hd__ha_1     u_ha   (.A(a), .B(b), .SUM(y[8]), .COUT(y[9]));
  sky130_fd_sc_hd__ebufn_1  u_ebuf (.A(a), .TE_B(te), .Z(z1));
  sky130_fd_sc_hd__einvp_1  u_einv (.A(a), .TE(te), .Z(z2));
endmodule
