// ppu.v: an NES-compatible Picture Processing Unit (2C02-like), one clock = one PPU dot.
//
// Frame: 262 scanlines x 341 dots. Lines 0-239 visible, 241 starts vblank, 261 is pre-render.
// CPU side: 8 registers ($2000-$2007) through cpu_addr/cpu_rd/cpu_wr. A register access is
// one clock with cpu_rd or cpu_wr high; read data is combinational (cpu_dout) in that clock,
// side effects (clear vblank, advance v, ...) happen on the clock edge.
// Memories inside: CHR 8 KB (pattern tables, loaded through chr_load_* or written by $2007),
// nametable RAM 2 KB (mirroring from the cartridge), palette 32 B, OAM 256 B.
// Output: one pixel per visible dot as a 6-bit NES colour index.
//
// Rendering follows the NESdev wiki "PPU rendering" / "PPU scrolling" descriptions:
// background tiles are fetched every 8 dots into 16-bit shift registers; scrolling uses the
// v/t/x/w registers. Simplification: sprite evaluation and sprite pattern fetches are done
// in one clock (dot 257 / dot 340) instead of being spread over dots 65-320.
module ppu (
    input  wire        clk,
    input  wire        rst_n,
    // CPU register port
    input  wire [2:0]  cpu_addr,
    input  wire        cpu_rd,
    input  wire        cpu_wr,
    input  wire [7:0]  cpu_din,
    output reg  [7:0]  cpu_dout,
    output wire        nmi,            // level: vblank && NMI enabled
    // cartridge
    input  wire        mirror_vertical,
    input  wire        chr_load_we,    // load CHR (ROM image) before running
    input  wire [12:0] chr_load_addr,
    input  wire [7:0]  chr_load_data,
    // video out
    output reg         pix_valid,
    output reg  [7:0]  pix_x,
    output reg  [7:0]  pix_y,
    output reg  [5:0]  pix_color,
    output wire        frame_start     // high for one clock at line 0, dot 0
);
    // ------------------------------------------------------------------ memories
    reg [7:0] chr [0:8191];
    reg [7:0] ciram [0:2047];
    reg [5:0] palette [0:31];
    reg [7:0] oam [0:255];

    // ------------------------------------------------------------------ registers
    reg [7:0] ctrl, mask;
    reg       vblank, spr0_hit, spr_overflow;
    reg [7:0] oam_addr;
    reg [14:0] v, t;      // loopy registers: yyy NN YYYYY XXXXX
    reg [2:0]  fine_x;
    reg        w;
    reg [7:0]  read_buf;

    wire rendering = mask[3] | mask[4];

    // ------------------------------------------------------------------ timing
    reg [8:0] dot, line;
    assign frame_start = (line == 0) && (dot == 0);
    wire visible_line = line < 240;
    wire pre_line     = line == 261;
    wire render_line  = visible_line | pre_line;

    // ------------------------------------------------------------------ PPU memory map
    function [10:0] nt_index(input [13:0] a);
        nt_index = mirror_vertical ? {a[10], a[9:0]} : {a[11], a[9:0]};
    endfunction
    function [4:0] pal_index(input [13:0] a);
        // $3F10/$3F14/$3F18/$3F1C mirror $3F00/$3F04/$3F08/$3F0C
        pal_index = (a[1:0] == 2'b00) ? {1'b0, a[3:0]} : a[4:0];
    endfunction
    function [7:0] vram_read(input [13:0] a);
        if (a < 14'h2000)      vram_read = chr[a[12:0]];
        else if (a < 14'h3F00) vram_read = ciram[nt_index(a)];
        else                   vram_read = {2'b00, palette[pal_index(a)]};
    endfunction

    // ------------------------------------------------------------------ CPU read data
    always @(*) begin
        case (cpu_addr)
            3'd2: cpu_dout = {vblank, spr0_hit, spr_overflow, read_buf[4:0]};
            3'd4: cpu_dout = oam[oam_addr];
            3'd7: cpu_dout = (v[13:0] >= 14'h3F00) ? {2'b00, palette[pal_index(v[13:0])]} : read_buf;
            default: cpu_dout = read_buf;   // write-only registers: open bus (approximation)
        endcase
    end
    assign nmi = vblank & ctrl[7];

    // ------------------------------------------------------------------ background state
    reg [7:0]  bg_nt, bg_at, bg_lo, bg_hi;           // latches for the next tile
    reg [15:0] sh_pat_lo, sh_pat_hi, sh_at_lo, sh_at_hi;
    wire [13:0] at_addr = 14'h23C0 | {2'b00, v[11:10], 4'b0000, v[9:7], v[4:2]};
    wire [13:0] pat_addr = {1'b0, ctrl[4], bg_nt, 1'b0, v[14:12]};

    // ------------------------------------------------------------------ sprite state (current line)
    reg [7:0] sp_lo [0:7], sp_hi [0:7], sp_attr [0:7], sp_x [0:7];
    reg [3:0] sp_count;
    reg       sp_zero_on_line;
    // candidates for the next line (found at dot 257)
    reg [7:0] nx_y [0:7], nx_tile [0:7], nx_attr [0:7], nx_x [0:7];
    reg [3:0] nx_count;
    reg       nx_zero;

    integer i, n;
    reg [8:0] diff;
    reg [3:0] row;
    reg [12:0] sa;
    reg [7:0] plo, phi;

    // ------------------------------------------------------------------ pixel composition
    reg [1:0] bg_pix, bg_pal;
    reg [1:0] sp_pix, sp_pal;
    reg       sp_front, sp_is_zero;
    reg [7:0] px;
    always @(*) begin
        px = dot[7:0] - 8'd1;
        bg_pix = {sh_pat_hi[15 - fine_x], sh_pat_lo[15 - fine_x]};
        bg_pal = {sh_at_hi[15 - fine_x], sh_at_lo[15 - fine_x]};
        if (!mask[3] || (!mask[1] && px < 8)) begin bg_pix = 0; bg_pal = 0; end
        sp_pix = 0; sp_pal = 0; sp_front = 0; sp_is_zero = 0;
        if (mask[4] && !(!mask[2] && px < 8)) begin
            for (n = 7; n >= 0; n = n - 1) begin     // lowest index wins: scan backwards
                if (n < sp_count && sp_x[n] == 0 && {sp_hi[n][7], sp_lo[n][7]} != 2'b00) begin
                    sp_pix = {sp_hi[n][7], sp_lo[n][7]};
                    sp_pal = sp_attr[n][1:0];
                    sp_front = !sp_attr[n][5];
                    sp_is_zero = (n == 0) && sp_zero_on_line;
                end
            end
        end
    end
    reg [4:0] final_index;
    always @(*) begin
        if (bg_pix == 0 && sp_pix == 0)      final_index = 5'd0;
        else if (bg_pix == 0)                final_index = {1'b1, sp_pal, sp_pix};
        else if (sp_pix == 0)                final_index = {1'b0, bg_pal, bg_pix};
        else if (sp_front)                   final_index = {1'b1, sp_pal, sp_pix};
        else                                 final_index = {1'b0, bg_pal, bg_pix};
    end

    // ------------------------------------------------------------------ main
    always @(posedge clk) begin
        if (chr_load_we) chr[chr_load_addr] <= chr_load_data;

        if (!rst_n) begin
            ctrl <= 0; mask <= 0; vblank <= 0; spr0_hit <= 0; spr_overflow <= 0;
            oam_addr <= 0; v <= 0; t <= 0; fine_x <= 0; w <= 0; read_buf <= 0;
            dot <= 0; line <= 0; pix_valid <= 0; sp_count <= 0;
            sp_zero_on_line <= 0;
        end else begin
            pix_valid <= 0;

            // ---------------- CPU register writes / reads with side effects
            if (cpu_wr) begin
                case (cpu_addr)
                    3'd0: begin ctrl <= cpu_din; t[11:10] <= cpu_din[1:0]; end
                    3'd1: mask <= cpu_din;
                    3'd3: oam_addr <= cpu_din;
                    3'd4: begin oam[oam_addr] <= cpu_din; oam_addr <= oam_addr + 1; end
                    3'd5: if (!w) begin t[4:0] <= cpu_din[7:3]; fine_x <= cpu_din[2:0]; w <= 1; end
                          else    begin t[14:12] <= cpu_din[2:0]; t[9:5] <= cpu_din[7:3]; w <= 0; end
                    3'd6: if (!w) begin t[14:8] <= {1'b0, cpu_din[5:0]}; w <= 1; end
                          else    begin t[7:0] <= cpu_din; v <= {t[14:8], cpu_din}; w <= 0; end
                    3'd7: begin
                        if (v[13:0] < 14'h2000)      chr[v[12:0]] <= cpu_din;          // CHR RAM
                        else if (v[13:0] < 14'h3F00) ciram[nt_index(v[13:0])] <= cpu_din;
                        else                         palette[pal_index(v[13:0])] <= cpu_din[5:0];
                        v <= v + (ctrl[2] ? 15'd32 : 15'd1);
                    end
                    default: ;
                endcase
            end
            if (cpu_rd) begin
                case (cpu_addr)
                    3'd2: begin vblank <= 0; w <= 0; end
                    3'd7: begin
                        // reads below $3F00 return the old buffer; palette reads refill it from the nametable "under" it
                        read_buf <= vram_read((v[13:0] >= 14'h3F00) ? (v[13:0] - 14'h1000) : v[13:0]);
                        v <= v + (ctrl[2] ? 15'd32 : 15'd1);
                    end
                    default: ;
                endcase
            end

            // ---------------- background pipeline (visible + pre-render lines)
            if (render_line && rendering) begin
                // the pixel of dot d is taken from bit 15 before this edge, then everything shifts.
                // A tile loaded into the low byte at dot 8k reaches bit 15 after the 8 shifts of
                // dots 8k+1 .. 8k+8, exactly when its first pixel is due.
                if ((dot >= 1 && dot <= 256) || (dot >= 321 && dot <= 336)) begin
                    sh_pat_lo <= sh_pat_lo << 1; sh_pat_hi <= sh_pat_hi << 1;
                    sh_at_lo  <= sh_at_lo << 1;  sh_at_hi  <= sh_at_hi << 1;
                end
                if ((dot >= 1 && dot <= 256) || (dot >= 321 && dot <= 336)) begin
                    case ((dot - 9'd1) & 9'd7)
                        0: bg_nt <= ciram[nt_index({2'b10, v[11:0]})];
                        2: begin
                            // pick the 2-bit palette of this 16x16 quadrant
                            bg_at <= ciram[nt_index(at_addr)] >> {v[6], v[1], 1'b0};
                        end
                        4: bg_lo <= chr[pat_addr[12:0]];
                        6: bg_hi <= chr[pat_addr[12:0] + 13'd8];
                        7: begin
                            // load the tile fetched in the last 8 dots into the low bytes
                            sh_pat_lo[7:0] <= bg_lo; sh_pat_hi[7:0] <= bg_hi;
                            sh_at_lo[7:0] <= {8{bg_at[0]}}; sh_at_hi[7:0] <= {8{bg_at[1]}};
                            // coarse X increment, wrapping into the next nametable
                            if (v[4:0] == 5'd31) begin v[4:0] <= 0; v[10] <= ~v[10]; end
                            else v[4:0] <= v[4:0] + 1;
                        end
                    endcase
                end
                if (dot == 256) begin   // Y increment
                    if (v[14:12] != 3'd7) v[14:12] <= v[14:12] + 1;
                    else begin
                        v[14:12] <= 0;
                        if (v[9:5] == 5'd29) begin v[9:5] <= 0; v[11] <= ~v[11]; end
                        else if (v[9:5] == 5'd31) v[9:5] <= 0;
                        else v[9:5] <= v[9:5] + 1;
                    end
                end
                if (dot == 257) begin   // horizontal bits t -> v
                    v[10] <= t[10]; v[4:0] <= t[4:0];
                end
                if (pre_line && dot >= 280 && dot <= 304) begin   // vertical bits t -> v
                    v[14:11] <= t[14:11]; v[9:5] <= t[9:5];
                end
            end

            // ---------------- sprites
            if (visible_line && rendering && dot >= 1 && dot <= 256) begin
                for (n = 0; n < 8; n = n + 1)
                    if (n < sp_count) begin
                        if (sp_x[n] > 0) sp_x[n] <= sp_x[n] - 1;
                        else begin sp_lo[n] <= sp_lo[n] << 1; sp_hi[n] <= sp_hi[n] << 1; end
                    end
            end
            if (render_line && dot == 257) begin
                // evaluation for the next line (simplified: all 64 entries in one clock)
                nx_count = 0; nx_zero = 0;
                for (i = 0; i < 64; i = i + 1) begin
                    diff = {1'b0, line[7:0]} - {1'b0, oam[4*i]};
                    if (!pre_line && diff < (ctrl[5] ? 16 : 8)) begin
                        if (nx_count < 8) begin
                            nx_y[nx_count[2:0]]    = oam[4*i];
                            nx_tile[nx_count[2:0]] = oam[4*i + 1];
                            nx_attr[nx_count[2:0]] = oam[4*i + 2];
                            nx_x[nx_count[2:0]]    = oam[4*i + 3];
                            if (i == 0) nx_zero = 1;
                            nx_count = nx_count + 1;
                        end else spr_overflow <= 1;
                    end
                end
            end
            if (render_line && dot == 340) begin
                // pattern fetch for the next line (simplified: all 8 in one clock)
                for (n = 0; n < 8; n = n + 1) begin
                    row = line[7:0] - nx_y[n];                     // next line = line + 1, OAM y is "line - 1"
                    if (nx_attr[n][7]) row = (ctrl[5] ? 4'd15 : 4'd7) - row;   // vertical flip
                    if (ctrl[5]) sa = {nx_tile[n][0], nx_tile[n][7:1], row[3], 1'b0, row[2:0]};
                    else         sa = {ctrl[3], nx_tile[n], 1'b0, row[2:0]};
                    plo = chr[sa]; phi = chr[sa + 13'd8];
                    if (nx_attr[n][6]) begin                        // horizontal flip
                        plo = {plo[0], plo[1], plo[2], plo[3], plo[4], plo[5], plo[6], plo[7]};
                        phi = {phi[0], phi[1], phi[2], phi[3], phi[4], phi[5], phi[6], phi[7]};
                    end
                    sp_lo[n] <= (n < nx_count) ? plo : 8'd0;
                    sp_hi[n] <= (n < nx_count) ? phi : 8'd0;
                    sp_attr[n] <= nx_attr[n];
                    sp_x[n] <= nx_x[n];
                end
                sp_count <= nx_count;
                sp_zero_on_line <= nx_zero;
            end

            // ---------------- pixel out (dots 1-256 of visible lines)
            if (visible_line && dot >= 1 && dot <= 256) begin
                pix_valid <= 1;
                pix_x <= px;
                pix_y <= line[7:0];
                pix_color <= palette[final_index] & (mask[0] ? 6'h30 : 6'h3F);
                if (sp_is_zero && bg_pix != 0 && sp_pix != 0 && mask[3] && mask[4] && px != 255) spr0_hit <= 1;
            end

            // ---------------- vblank flags
            if (line == 241 && dot == 1) vblank <= 1;
            if (pre_line && dot == 1) begin vblank <= 0; spr0_hit <= 0; spr_overflow <= 0; end

            // ---------------- dot / line counters
            if (dot == 340) begin
                dot <= 0;
                line <= (line == 261) ? 9'd0 : line + 1;
            end else dot <= dot + 1;
        end
    end
endmodule
