// fastmpy.v  (MOD perf)
// Drop-in replacement for slowmpy (same ports, same o_busy/o_done handshake, same exact
// signed product), but it consumes K bits of i_b per clock instead of 1.
//   slowmpy: NA + 2 clocks          (22-bit: 24 clocks)
//   fastmpy: ceil(NA/K) + 2 clocks  (22-bit, K=4: 8 clocks)
// Area: one (NA+NB) x (K+1) bit multiply-add per clock instead of a 1-bit add.
//
// Math: b (signed, NA bits) is sign-extended to NSTEPS*K bits and split into K-bit chunks.
//   a*b = sum_{j<last} a * unsigned(chunk_j) * 2^(jK)  +  a * signed(chunk_last) * 2^(last*K)
// a is shifted left by K every clock, so each step only needs a small multiply.
module fastmpy #(
    parameter LGNA = 5,
    parameter [LGNA:0] NA = 20,
    parameter K = 4,                       // bits of b per clock
    localparam NB = NA,
    localparam NSTEPS = (NA + K - 1) / K
) (
    input  wire i_clk, i_reset,            // i_reset is active low, like slowmpy here
    input  wire i_stb,
    input  wire signed [NA-1:0] i_a,
    input  wire signed [NB-1:0] i_b,
    input  wire i_aux,
    output reg  o_busy, o_done,
    output reg  signed [NA+NB-1:0] o_p,
    output reg  o_aux
);
    reg [LGNA-1:0] count;
    reg signed [NA+NB-1:0] acc;            // running sum
    reg signed [NA+NB-1:0] a_sh;           // a << (j*K)
    reg [NSTEPS*K-1:0] b_rem;              // remaining chunks of b, low chunk first
    reg aux, almost_done;

    wire last = (count == 0);
    // low chunk of b: unsigned, except the top chunk which carries the sign
    wire signed [K:0] chunk = last ? {b_rem[K-1], b_rem[K-1:0]} : {1'b0, b_rem[K-1:0]};
    wire signed [NA+NB+K:0] term = a_sh * chunk;

    always @(posedge i_clk)
        almost_done <= i_reset && o_busy && last;

    always @(posedge i_clk) begin
        if (!i_reset) begin
            aux <= 0; o_done <= 0; o_busy <= 0;
        end else if (!o_busy) begin
            o_done <= 0;
            o_busy <= i_stb;
            aux <= i_aux;
        end else if (almost_done) begin
            o_done <= 1;
            o_busy <= 0;
        end else begin
            o_done <= 0;
        end
    end

    always @(posedge i_clk) begin
        if (!o_busy) begin
            count <= NSTEPS[LGNA-1:0] - 1;
            acc   <= 0;
            a_sh  <= {{NB{i_a[NA-1]}}, i_a};                       // sign-extend a
            b_rem <= {{(NSTEPS*K-NB){i_b[NB-1]}}, i_b};            // sign-extend b
        end else if (!almost_done) begin
            acc   <= acc + term[NA+NB-1:0];
            a_sh  <= a_sh <<< K;
            b_rem <= b_rem >> K;
            count <= count - 1;
        end
    end

    always @(posedge i_clk)
        if (almost_done) begin
            o_p   <= acc;
            o_aux <= aux;
        end
endmodule
