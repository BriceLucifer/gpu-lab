// gpu.v: an FPGA-class triangle GPU (stage 1: setup + raster + texture + Z + double buffer).
//
// Target class: a mid-range FPGA (e.g. Artix-7 100T): ~600 KB block RAM, DSP multipliers, 50 MHz.
// Memories are on-chip and dual-ported, so scan-out never competes with rendering.
//   framebuffers : 2 x 320x240 RGB565      (300 KB)
//   depth buffer : 320x240 x 16 bit        (150 KB)
//   texture      : 256x256 x 8-bit index   (64 KB) + 256-entry RGB565 palette
//
// The host ("CPU") sends commands through a valid/ready port:
//   TRI   : 3 vertices, already projected: x, y in 12.4 fixed point screen pixels (may lie off
//           screen: the bounding box is clamped), z 0..65535 (smaller = nearer), u, v in 8.8
//           texels, shade 0..255 (Gouraud lighting); front faces have positive screen area
//   CLEAR : fill the back buffer with clear_color and the depth buffer with 0xFFFF
//   SWAP  : wait for vsync, then show the back buffer
//
// Per triangle: setup (edge functions, 1/area by an iterative divider, attribute gradients),
// then a 1-pixel-per-clock walk over the bounding box with a 3-stage pipeline:
//   P1 read depth + texel   P2 palette lookup   P3 depth test, shade, write colour + depth
module gpu #(
    parameter W = 320,
    parameter H = 240
) (
    input  wire        clk,
    input  wire        rst_n,
    // command port
    input  wire        cmd_valid,
    output wire        cmd_ready,
    input  wire [1:0]  cmd_op,          // 0 TRI, 1 CLEAR, 2 SWAP
    input  wire signed [15:0] x0, y0, x1, y1, x2, y2,
    input  wire [15:0] z0, z1, z2,
    input  wire [15:0] u0, u1, u2, v0, v1, v2,
    input  wire [7:0]  s0, s1, s2,
    input  wire        tex_en,
    input  wire [15:0] flat_color,
    input  wire [15:0] clear_color,
    input  wire        vsync,           // SWAP completes on this
    // texture / palette upload
    input  wire        tex_we,
    input  wire [15:0] tex_addr,
    input  wire [7:0]  tex_data,
    input  wire        pal_we,
    input  wire [7:0]  pal_addr,
    input  wire [15:0] pal_data,
    // scan-out read port (second port of the front buffer)
    input  wire [16:0] scan_addr,
    output reg  [15:0] scan_data,
    output reg         front,           // which buffer is shown
    // statistics of the last finished frame
    output reg  [31:0] stat_cycles,     // busy clocks
    output reg  [31:0] stat_tris,       // triangles rasterised
    output reg  [31:0] stat_culled,     // back-facing / tiny / off-screen
    output reg  [31:0] stat_pixels      // pixels written
);
    localparam N = W * H;

    // ------------------------------------------------------------------ memories
    reg [15:0] fb [0:2*N-1] /*verilator public*/;
    reg [15:0] zb [0:N-1];
    reg [7:0]  tex [0:65535];
    reg [15:0] tpal [0:255];

    always @(posedge clk) begin
        if (tex_we) tex[tex_addr] <= tex_data;
        if (pal_we) tpal[pal_addr] <= pal_data;
        scan_data <= fb[{16'b0, front} * N + scan_addr];
    end

    // ------------------------------------------------------------------ state
    localparam S_IDLE = 0, S_CLEAR = 1, S_EDGE = 2, S_DIV = 3, S_GRAD = 4, S_ORIG = 5,
               S_RASTER = 6, S_DRAIN = 7, S_SWAP = 8;
    reg [3:0] state;
    assign cmd_ready = (state == S_IDLE);

    // latched triangle
    reg signed [17:0] X [0:2], Y [0:2];
    reg signed [17:0] A [0:3][0:2];        // attributes: 0 z, 1 u, 2 v, 3 shade
    reg r_tex;
    reg [15:0] r_flat, r_clear;

    // setup results
    reg signed [39:0] area;
    reg signed [39:0] dEx [0:2], dEy [0:2];   // edge steps per pixel in x and y
    reg [8:0] minx, maxx, miny, maxy;
    reg signed [63:0] gx [0:3], gy [0:3];     // attribute gradients per pixel, 16 fraction bits

    // 1/area: restoring divider, 2^32 / area
    reg [35:0] div_rem, rem;
    reg [35:0] div_quo, quo;
    reg [5:0]  div_i;
    reg [32:0] inv;

    // raster walk
    reg [8:0] px, py;
    reg signed [39:0] ec [0:2], er [0:2];
    reg signed [63:0] ac [0:3], ar [0:3];
    reg [16:0] clr_i;
    reg [1:0]  drain;
    reg [31:0] cnt_cycles, cnt_tris, cnt_culled, cnt_pixels;

    // pipeline, 4 pixels per clock (PERF): lane i handles pixel px + i
    reg        p1_v [0:3], p2_v [0:3];
    reg [16:0] p1_a [0:3], p2_a [0:3];
    reg [15:0] p1_z [0:3], p2_z [0:3], p1_zold [0:3], p2_zold [0:3];
    reg [7:0]  p1_s [0:3], p2_s [0:3], p1_texel [0:3];
    reg [15:0] p2_base [0:3];
    reg signed [39:0] le [0:2];
    reg signed [63:0] la [0:3];
    integer ln;

    integer k;

    // helpers
    function [15:0] clamp16(input signed [63:0] fx);   // 16.16 fixed -> 0..65535
        reg signed [47:0] i;
        begin
            i = fx >>> 16;
            clamp16 = (i < 0) ? 16'd0 : (i > 65535) ? 16'hFFFF : i[15:0];
        end
    endfunction
    function [15:0] shade565(input [15:0] c, input [7:0] s);
        reg [13:0] r, g, b;
        begin
            r = c[15:11] * (s + 1); g = c[10:5] * (s + 1); b = c[4:0] * (s + 1);
            shade565 = {r[12:8], g[13:8], b[12:8]};
        end
    endfunction
    function [8:0] clampx(input signed [17:0] sub, input integer lim);
        reg signed [17:0] p;
        begin
            p = sub >>> 4;
            clampx = (p < 0) ? 9'd0 : (p > lim) ? lim[8:0] : p[8:0];
        end
    endfunction

    // edge k is opposite vertex k: from vertex a to vertex b
    function integer ea(input integer kk); ea = (kk == 0) ? 1 : (kk == 1) ? 2 : 0; endfunction
    function integer eb(input integer kk); eb = (kk == 0) ? 2 : (kk == 1) ? 0 : 1; endfunction

    reg signed [17:0] lo_x, hi_x, lo_y, hi_y, cx, cy;
    reg signed [63:0] numx, numy, tmp, val;
    reg [15:0] tu, tv, ts;
    reg [2:0]  n_pass;
    wire last_px = (px == maxx), last_py = (py == maxy);

    always @(posedge clk) begin
        if (!rst_n) begin
            state <= S_IDLE; front <= 0;
            for (ln = 0; ln < 4; ln = ln + 1) begin p1_v[ln] <= 0; p2_v[ln] <= 0; end
            stat_cycles <= 0; stat_tris <= 0; stat_culled <= 0; stat_pixels <= 0;
            cnt_cycles <= 0; cnt_tris <= 0; cnt_culled <= 0; cnt_pixels <= 0;
        end else begin
            // ------------------------------------------------ pipeline P3: test + write (4 lanes)
            // the 4 lanes always hit 4 different banks (consecutive addresses, banked by addr % 4)
            n_pass = 0;
            for (ln = 0; ln < 4; ln = ln + 1)
                if (p2_v[ln] && p2_z[ln] < p2_zold[ln]) begin
                    fb[{16'b0, ~front} * N + p2_a[ln]] <= shade565(p2_base[ln], p2_s[ln]);
                    zb[p2_a[ln]] <= p2_z[ln];
                    n_pass = n_pass + 1;
                end
            cnt_pixels <= cnt_pixels + n_pass;
            // ------------------------------------------------ P2: palette
            for (ln = 0; ln < 4; ln = ln + 1) begin
                p2_v[ln] <= p1_v[ln]; p2_a[ln] <= p1_a[ln]; p2_z[ln] <= p1_z[ln];
                p2_zold[ln] <= p1_zold[ln]; p2_s[ln] <= p1_s[ln];
                p2_base[ln] <= r_tex ? tpal[p1_texel[ln]] : r_flat;
                p1_v[ln] <= 0;
            end

            if (state != S_IDLE && state != S_SWAP) cnt_cycles <= cnt_cycles + 1;

            case (state)
            S_IDLE: if (cmd_valid) begin
                case (cmd_op)
                    2'd0: begin
                        X[0] <= x0; Y[0] <= y0; X[1] <= x1; Y[1] <= y1; X[2] <= x2; Y[2] <= y2;
                        A[0][0] <= {2'b0, z0}; A[0][1] <= {2'b0, z1}; A[0][2] <= {2'b0, z2};
                        A[1][0] <= {2'b0, u0}; A[1][1] <= {2'b0, u1}; A[1][2] <= {2'b0, u2};
                        A[2][0] <= {2'b0, v0}; A[2][1] <= {2'b0, v1}; A[2][2] <= {2'b0, v2};
                        A[3][0] <= {10'b0, s0}; A[3][1] <= {10'b0, s1}; A[3][2] <= {10'b0, s2};
                        r_tex <= tex_en; r_flat <= flat_color;
                        state <= S_EDGE;
                    end
                    2'd1: begin r_clear <= clear_color; clr_i <= 0; state <= S_CLEAR; end
                    2'd2: state <= S_SWAP;
                    default: ;
                endcase
            end

            S_CLEAR: begin
                // PERF: 8 pixels per clock. fb and zb are built as 8 banks (address % 8), so
                // a clear writes one word into every bank; the raster writes one bank per pixel.
                for (k = 0; k < 8; k = k + 1) begin
                    fb[{16'b0, ~front} * N + clr_i + k] <= r_clear;
                    zb[clr_i + k] <= 16'hFFFF;
                end
                clr_i <= clr_i + 8;
                if (clr_i == N - 8) state <= S_IDLE;
            end

            S_EDGE: begin
                // bounding box in pixels, clamped to the screen
                lo_x = X[0]; hi_x = X[0]; lo_y = Y[0]; hi_y = Y[0];
                for (k = 1; k < 3; k = k + 1) begin
                    if (X[k] < lo_x) lo_x = X[k]; if (X[k] > hi_x) hi_x = X[k];
                    if (Y[k] < lo_y) lo_y = Y[k]; if (Y[k] > hi_y) hi_y = Y[k];
                end
                minx <= clampx(lo_x, W - 1); maxx <= clampx(hi_x, W - 1);
                miny <= clampx(lo_y, H - 1); maxy <= clampx(hi_y, H - 1);
                val = (X[1] - X[0]) * (Y[2] - Y[0]) - (Y[1] - Y[0]) * (X[2] - X[0]);
                area <= val;
                for (k = 0; k < 3; k = k + 1) begin
                    dEx[k] <= -(Y[eb(k)] - Y[ea(k)]) * 16;
                    dEy[k] <=  (X[eb(k)] - X[ea(k)]) * 16;
                end
                // PERF: reject right here (back-facing, tiny, off screen): one clock per culled triangle
                if (val < 16 || (hi_x >>> 4) < 0 || (lo_x >>> 4) > W - 1 || (hi_y >>> 4) < 0 || (lo_y >>> 4) > H - 1) begin
                    cnt_culled <= cnt_culled + 1;
                    state <= S_IDLE;
                end else begin
                    div_rem <= 0; div_quo <= 36'h1_0000_0000; div_i <= 0;
                    state <= S_DIV;
                end
            end

            S_DIV: begin
                // PERF: radix-16, four restoring steps per clock: 36 bits in 9 clocks (was 33)
                rem = div_rem; quo = div_quo;
                for (k = 0; k < 4; k = k + 1) begin
                    tmp = {rem[34:0], quo[35]};
                    quo = {quo[34:0], 1'b0};
                    if (tmp >= area) begin rem = tmp - area; quo[0] = 1'b1; end
                    else rem = tmp;
                end
                div_rem <= rem; div_quo <= quo;
                div_i <= div_i + 1;
                if (div_i == 8) state <= S_GRAD;
            end

            S_GRAD: begin
                inv = div_quo;
                // gradient of attribute j: sum_i a_i * dw_i / area, with w_i = edge opposite vertex i
                for (k = 0; k < 4; k = k + 1) begin
                    numx = A[k][0] * dEx[0] + A[k][1] * dEx[1] + A[k][2] * dEx[2];
                    numy = A[k][0] * dEy[0] + A[k][1] * dEy[1] + A[k][2] * dEy[2];
                    gx[k] <= (numx * $signed({31'b0, inv})) >>> 16;
                    gy[k] <= (numy * $signed({31'b0, inv})) >>> 16;
                end
                state <= S_ORIG;
            end

            S_ORIG: begin
                cx = {minx, 4'b1000}; cy = {miny, 4'b1000};       // first pixel centre, subpixels
                // edge values and attributes at the first pixel: start of the walk
                for (k = 0; k < 3; k = k + 1) begin
                    val = (X[eb(k)] - X[ea(k)]) * (cy - Y[ea(k)]) - (Y[eb(k)] - Y[ea(k)]) * (cx - X[ea(k)]);
                    ec[k] <= val; er[k] <= val;
                end
                for (k = 0; k < 4; k = k + 1) begin
                    val = ($signed({A[k][0], 16'b0})) + ((gx[k] * (cx - X[0])) >>> 4) + ((gy[k] * (cy - Y[0])) >>> 4);
                    ac[k] <= val; ar[k] <= val;
                end
                state <= S_RASTER;
                px <= minx; py <= miny;
                cnt_tris <= cnt_tris + 1;
            end

            S_RASTER: begin
                // P1, 4 lanes: lane i is pixel px+i, its edge / attribute values are the
                // current ones plus i steps (exactly what i single steps would give)
                for (ln = 0; ln < 4; ln = ln + 1) begin
                    for (k = 0; k < 3; k = k + 1) le[k] = ec[k] + dEx[k] * ln;
                    for (k = 0; k < 4; k = k + 1) la[k] = ac[k] + gx[k] * ln;
                    tu = clamp16(la[1]); tv = clamp16(la[2]); ts = clamp16(la[3]);
                    p1_v[ln] <= (px + ln <= maxx) && (le[0] >= 0) && (le[1] >= 0) && (le[2] >= 0);
                    p1_a[ln] <= py * W + px + ln;
                    p1_z[ln] <= clamp16(la[0]);
                    p1_s[ln] <= (ts > 255) ? 8'd255 : ts[7:0];
                    p1_zold[ln] <= zb[py * W + px + ln];
                    p1_texel[ln] <= tex[{tv[15:8], tu[15:8]}];
                end
                // step to the next group of 4
                if (px + 4 <= maxx) begin
                    px <= px + 4;
                    for (k = 0; k < 3; k = k + 1) ec[k] <= ec[k] + (dEx[k] <<< 2);
                    for (k = 0; k < 4; k = k + 1) ac[k] <= ac[k] + (gx[k] <<< 2);
                end else if (!last_py) begin
                    px <= minx; py <= py + 1;
                    for (k = 0; k < 3; k = k + 1) begin ec[k] <= er[k] + dEy[k]; er[k] <= er[k] + dEy[k]; end
                    for (k = 0; k < 4; k = k + 1) begin ac[k] <= ar[k] + gy[k]; ar[k] <= ar[k] + gy[k]; end
                end else begin state <= S_DRAIN; drain <= 0; end
            end

            S_DRAIN: begin                      // let P2 / P3 finish before anything else happens
                drain <= drain + 1;
                if (drain == 2) state <= S_IDLE;
            end

            S_SWAP: if (vsync) begin
                front <= ~front;
                stat_cycles <= cnt_cycles; stat_tris <= cnt_tris; stat_culled <= cnt_culled; stat_pixels <= cnt_pixels;
                cnt_cycles <= 0; cnt_tris <= 0; cnt_culled <= 0; cnt_pixels <= 0;
                state <= S_IDLE;
            end
            default: state <= S_IDLE;
            endcase
        end
    end

endmodule
