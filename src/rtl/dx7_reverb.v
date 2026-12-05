`timescale 1ns / 1ps
`default_nettype none
/* dx7_reverb.v - the reverb of the DX7 core (Ф3): Freeverb (Jezar at Dreampoint, public domain) in integers, mono
   in (the TG send sum of dx7_fm, smp_s), stereo wet out; per channel 8 lowpass-feedback combs + 4 allpasses
   (g 0.5), the right channel's lines 23 samples longer; Freeverb's lengths scaled to 48 kHz. Its C model, bit for
   bit: src/sim/engine/dx7_reverb.c (tb: src/sim/tb_rvb.cpp).

   The lines (24 x 2048 samples, 16 bits, two a word, 96 KB) are in the SDRAM from RVB_BASE: the block RAM is
   full. The sends are taken in blocks of 32; at the boundary of a block the block just taken is processed (during
   the next block: line by line, each line read for the 32 samples in up to 3 bursts of 8 words, computed, its 32
   new samples written back as 16 words) and played during the block after: out[n] = reverb(in[n - 64]). A line
   is a ring of 2048: written at w = 32 * block .. + 31 (whole aligned words), read at w - len (bursts from the
   16-sample line below); samples before the first write of the ring (after an enable) read 0.
   SDRAM time: ~11k of the ~50k clocks of a block (75 MHz); the SoC gives the port the lowest priority, and the
   port drops cyc between transactions. A block not done at the next boundary counts in overrun.

   One block RAM (512 x 32), port A the processor, port B the samples:
     0..23 the words read of a line, 32..63 acc[j], 64..79 the new words of a line, 96..111 the combs' stores,
     128..191 the sends (2 blocks x 32), 192..319 the wet out (2 blocks x {L, R} x 32).
   Per sample of a line 7 clocks, one product each at most (4 DSP48: y * damp2, store * damp1, store * fb,
   acc * wet). */
module dx7_reverb #(
	parameter [22:0] RVB_BASE = 23'h7E0000   // word address (byte 0x1F80000 of the SDRAM = CPU 0x11F80000)
) (
	input  wire        clk,
	input  wire        reset,
	// the registers (taken at a boundary)
	input  wire        en,
	input  wire [14:0] fb,                 // Q15, < 1
	input  wire [14:0] damp1,              // Q15, < 1 (damp2 = 1 - damp1: the stores stay in 16 bits)
	input  wire [15:0] wet,
	output reg  [15:0] overrun = 16'd0,
	// the samples: a send in at each strobe, the wet out 3 clocks later
	input  wire        smp_stb,
	input  wire signed [15:0] send,
	output reg         wet_stb = 1'b0,
	output reg  signed [15:0] wet_l = 16'sd0,
	output reg  signed [15:0] wet_r = 16'sd0,
	// the SDRAM (wishbone master: 8-word bursts CTI 010 / 111 read, single words written)
	output reg         m_cyc = 1'b0,
	output reg         m_we = 1'b0,
	output wire [24:2] m_adr,
	output wire [2:0]  m_cti,
	output reg  [31:0] m_wdat = 32'd0,
	input  wire        m_ack,
	input  wire [31:0] m_dat
);

// ------------------------------------------------------------------ the block RAM

reg [31:0] mem [0:511];
integer mi;
initial for (mi = 0; mi < 512; mi = mi + 1) mem[mi] = 32'd0;

reg  [8:0]  a_adr;
reg         a_we;
reg  [31:0] a_wd;
reg  [31:0] a_q = 32'd0;
always @(posedge clk) begin
	if (a_we) mem[a_adr] <= a_wd;
	a_q <= mem[a_adr];
end

reg  [8:0]  b_adr;
reg         b_we;
reg  [31:0] b_q = 32'd0;
always @(posedge clk) begin
	if (b_we) mem[b_adr] <= { { 16 { send[15] } }, send };
	b_q <= mem[b_adr];
end

// ------------------------------------------------------------------ the samples (port B)

reg [1:0] bs = 2'd0;          // 0 idle, 1 read L, 2 read R, 3 out
reg [4:0] pos = 5'd0;
reg bc = 1'b0;                // the block being taken / played
reg en_cur = 1'b0, f1 = 1'b0, f2 = 1'b0;
reg signed [15:0] lq = 16'sd0;
wire bnd = (bs == 2'd3) && (pos == 5'd31);

always @(*) begin
	b_we = 1'b0;
	b_adr = 9'd128 + { 3'd0, bc, pos };
	case (bs)
	2'd0: b_we = smp_stb;
	2'd1: b_adr = 9'd192 + { 2'd0, bc, 1'b0, pos };
	2'd2: b_adr = 9'd192 + { 2'd0, bc, 1'b1, pos };
	default: ;
	endcase
end

reg go = 1'b0, busy = 1'b0, rst_blk = 1'b0, pb = 1'b0;
reg [14:0] p_fb = 15'd0, p_damp1 = 15'd0;
reg [15:0] p_wet = 16'd0;

always @(posedge clk) begin
	wet_stb <= 1'b0;
	go <= 1'b0;
	if (reset) begin
		bs <= 2'd0; pos <= 5'd0; en_cur <= 1'b0; f1 <= 1'b0; f2 <= 1'b0; overrun <= 16'd0;
	end else begin
		case (bs)
		2'd0: if (smp_stb) bs <= 2'd1;
		2'd1: bs <= 2'd2;
		2'd2: begin lq <= b_q[15:0]; bs <= 2'd3; end
		default: begin
			wet_l <= f2 ? lq : 16'sd0;
			wet_r <= f2 ? $signed(b_q[15:0]) : 16'sd0;
			wet_stb <= 1'b1;
			pos <= pos + 5'd1;
			bs <= 2'd0;
			if (pos == 5'd31) begin
				bc <= ~bc;
				f2 <= f1; f1 <= en_cur; en_cur <= en;
				if (en_cur) begin
					if (busy) overrun <= overrun + 16'd1;
					go <= 1'b1; pb <= bc; rst_blk <= ~f1;
					p_fb <= fb; p_damp1 <= damp1; p_wet <= wet;
				end
			end
		end
		endcase
	end
end

// ------------------------------------------------------------------ the processor (port A, the SDRAM)

function [10:0] line_len(input [4:0] l);
	case (l)
	5'd0: line_len = 11'd1215;  5'd1: line_len = 11'd1293;  5'd2: line_len = 11'd1390;  5'd3: line_len = 11'd1476;
	5'd4: line_len = 11'd1548;  5'd5: line_len = 11'd1623;  5'd6: line_len = 11'd1695;  5'd7: line_len = 11'd1760;
	5'd8: line_len = 11'd605;   5'd9: line_len = 11'd480;   5'd10: line_len = 11'd371;  5'd11: line_len = 11'd245;
	5'd12: line_len = 11'd1240; 5'd13: line_len = 11'd1318; 5'd14: line_len = 11'd1415; 5'd15: line_len = 11'd1501;
	5'd16: line_len = 11'd1573; 5'd17: line_len = 11'd1648; 5'd18: line_len = 11'd1720; 5'd19: line_len = 11'd1785;
	5'd20: line_len = 11'd630;  5'd21: line_len = 11'd505;  5'd22: line_len = 11'd396;  default: line_len = 11'd270;
	endcase
endfunction

localparam [2:0] P_IDLE = 3'd0, P_LINE = 3'd1, P_LST = 3'd2, P_FETCH = 3'd3, P_COMP = 3'd4, P_SST = 3'd5,
	P_WRD = 3'd6, P_WRQ = 3'd7;
reg [2:0] ps = P_IDLE;
reg [4:0] l = 5'd0;           // the line: c * 12 + k
reg c = 1'b0;
reg [3:0] k = 4'd0;
reg [5:0] bw = 6'd0;          // blocks since the restart (the ring position 32 * bw)
reg full = 1'b0;              // bw has wrapped: every read is of a written sample
reg [10:0] len = 11'd0, r0 = 11'd0;
reg [1:0] fb_n = 2'd0;        // the burst (0..2)
reg [3:0] wi = 4'd0;          // the word of a burst / of the write
reg [4:0] j = 5'd0;
reg [2:0] cs = 3'd0;
wire comb = ~k[3];
wire last_ap = (k == 4'd11);

reg [9:0] m_lo = 10'd0;   // the word in the line's ring
assign m_adr = RVB_BASE | { 8'd0, l, m_lo };
assign m_cti = m_we ? 3'b000 : (wi[2:0] == 3'd7) ? 3'b111 : 3'b010;

wire [5:0] so = { 2'd0, r0[3:0] } + { 1'b0, j };   // the sample in the words read
wire vld = full || ({ bw, j } >= len);

reg signed [15:0] y = 16'sd0, st = 16'sd0, x = 16'sd0, wbv = 16'sd0, wbe = 16'sd0;
reg signed [20:0] accv = 21'sd0, an = 21'sd0;
reg signed [35:0] p1 = 36'sd0, p2 = 36'sd0, p3 = 36'sd0, p4 = 36'sd0;

wire signed [17:0] damp2 = 18'sd32768 - $signed({ 3'b000, p_damp1 });
wire signed [35:0] st_sum = p1 + p2;
wire signed [20:0] y21 = { { 5 { y[15] } }, y };
wire signed [35:0] p3s = p3 >>> 15;
wire signed [20:0] cw = $signed({ { 5 { x[15] } }, x }) + p3s[20:0];
wire signed [20:0] aw = accv + (y21 >>> 1);
wire signed [20:0] an_c = y21 - accv;
wire signed [20:0] acc_c = (k == 4'd0) ? y21 : accv + y21;
wire signed [17:0] a18 = (an > 21'sd131071) ? 18'sd131071 : (an < -21'sd131072) ? -18'sd131072 : an[17:0];
wire signed [35:0] p4s = p4 >>> 15;

function signed [15:0] sat16(input signed [20:0] v);
	sat16 = (v[20:15] == {6{v[15]}}) ? v[15:0] : v[20] ? -16'sd32768 : 16'sd32767;
endfunction

always @(*) begin
	a_we = 1'b0;
	a_adr = 9'd0;
	a_wd = 32'd0;
	case (ps)
	P_LINE: a_adr = 9'd96 + { 5'd0, c, k[2:0] };
	P_FETCH: begin a_we = m_cyc & m_ack; a_adr = { 4'd0, fb_n, wi[2:0] }; a_wd = m_dat; end
	P_COMP:
		if (comb) case (cs)
		3'd0: a_adr = { 4'd0, so[5:1] };
		3'd1: a_adr = 9'd128 + { 3'd0, pb, j };
		3'd2: a_adr = 9'd32 + { 4'd0, j };
		3'd5: begin a_we = 1'b1; a_adr = 9'd32 + { 4'd0, j }; a_wd = { { 11 { acc_c[20] } }, acc_c }; end
		3'd6: begin a_we = j[0]; a_adr = 9'd64 + { 5'd0, j[4:1] }; a_wd = { wbv, wbe }; end
		default: ;
		endcase
		else case (cs)
		3'd0: a_adr = { 4'd0, so[5:1] };
		3'd1: a_adr = 9'd32 + { 4'd0, j };
		3'd3: begin a_we = 1'b1; a_adr = 9'd32 + { 4'd0, j }; a_wd = { { 11 { an_c[20] } }, an_c }; end
		3'd4: begin a_we = j[0]; a_adr = 9'd64 + { 5'd0, j[4:1] }; a_wd = { wbv, wbe }; end
		3'd5: begin a_we = last_ap; a_adr = 9'd192 + { 2'd0, pb, c, j }; a_wd = { 16'd0, sat16(p4s[20:0]) }; end
		default: ;
		endcase
	P_SST: begin a_we = 1'b1; a_adr = 9'd96 + { 5'd0, c, k[2:0] }; a_wd = { 16'd0, st }; end
	P_WRD: a_adr = 9'd64 + { 5'd0, wi };
	default: ;
	endcase
end

always @(posedge clk) begin
	if (reset) begin
		ps <= P_IDLE; busy <= 1'b0; m_cyc <= 1'b0; m_we <= 1'b0;
	end else case (ps)
	P_IDLE: if (go) begin
		busy <= 1'b1; l <= 5'd0; c <= 1'b0; k <= 4'd0;
		if (rst_blk) begin bw <= 6'd0; full <= 1'b0; end
		ps <= P_LINE;
	end
	P_LINE: begin
		len <= line_len(l);
		r0 <= { bw, 5'd0 } - line_len(l);
		fb_n <= 2'd0; wi <= 4'd0; j <= 5'd0; cs <= 3'd0;
		ps <= comb ? P_LST : P_FETCH;
	end
	P_LST: begin
		st <= rst_blk ? 16'sd0 : $signed(a_q[15:0]);
		ps <= P_FETCH;
	end
	P_FETCH: if (m_cyc && m_ack) begin
		wi <= wi + 4'd1;
		if (wi[2:0] == 3'd7) begin
			m_cyc <= 1'b0; wi <= 4'd0;
			fb_n <= fb_n + 2'd1;
			if (fb_n == 2'd2) ps <= P_COMP;
		end
	end else if (!m_cyc) begin   // a clock without cyc before each burst: the CPU may take the SDRAM
		m_cyc <= 1'b1; m_we <= 1'b0;
		m_lo <= { r0[10:4] + { 5'd0, fb_n }, 3'd0 };
	end
	P_COMP: begin
		cs <= (cs == 3'd6) ? 3'd0 : cs + 3'd1;
		if (comb) case (cs)
		3'd1: y <= vld ? $signed(so[0] ? a_q[31:16] : a_q[15:0]) : 16'sd0;
		3'd2: begin
			x <= $signed(a_q[15:0]) >>> 3;
			p1 <= y * damp2;
			p2 <= st * $signed({ 3'b000, p_damp1 });
		end
		3'd3: begin accv <= $signed(a_q[20:0]); st <= st_sum[30:15]; end
		3'd4: p3 <= st * $signed({ 3'b000, p_fb });
		3'd5: wbv <= sat16(cw);
		3'd6: if (!j[0]) wbe <= wbv;
		default: ;
		endcase
		else case (cs)
		3'd1: y <= vld ? $signed(so[0] ? a_q[31:16] : a_q[15:0]) : 16'sd0;
		3'd2: accv <= $signed(a_q[20:0]);
		3'd3: begin wbv <= sat16(aw); an <= an_c; end
		3'd4: begin p4 <= a18 * $signed({ 2'b00, p_wet }); if (!j[0]) wbe <= wbv; end
		default: ;
		endcase
		if (cs == 3'd6) begin
			j <= j + 5'd1;
			if (j == 5'd31) ps <= comb ? P_SST : P_WRD;
		end
	end
	P_SST: ps <= P_WRD;
	P_WRD: ps <= P_WRQ;
	P_WRQ: if (!m_cyc) begin
		m_cyc <= 1'b1; m_we <= 1'b1; m_wdat <= a_q;
		m_lo <= { bw, wi };
	end else if (m_ack) begin
		m_cyc <= 1'b0; m_we <= 1'b0;
		wi <= wi + 4'd1;
		if (wi != 4'd15) ps <= P_WRD;
		else begin
			l <= l + 5'd1;
			if (k == 4'd11) begin c <= 1'b1; k <= 4'd0; end else k <= k + 4'd1;
			ps <= P_LINE;
			if (l == 5'd23) begin
				bw <= bw + 6'd1;
				if (bw == 6'd63) full <= 1'b1;
				busy <= 1'b0; ps <= P_IDLE;
			end
		end
	end
	endcase
end

endmodule
