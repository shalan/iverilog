module dut (input clk, input rst_n, input [7:0] a, input [7:0] b, input [1:0] op,
            output reg [7:0] y);
  reg [7:0] ra, rb; reg [1:0] rop;
  always @(posedge clk or negedge rst_n)
    if (!rst_n) begin ra <= 0; rb <= 0; rop <= 0; y <= 0; end
    else begin
      ra <= a; rb <= b; rop <= op;
      case (rop)
        2'd0: y <= ra + rb;
        2'd1: y <= ra ^ rb;
        2'd2: y <= ra & rb;
        2'd3: y <= ra - rb;
      endcase
    end
endmodule
