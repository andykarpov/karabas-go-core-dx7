`timescale 1ns / 1ps
`default_nettype none
/* dx7_engine.v - Ф1 stand-in for the DX7 engine (docs/PLAN.md): the same place in dx7_soc as the voice engine of
   the FT2 core it replaces (CPU window 0x80001000..0x80002fff, external interrupt 0, the 48 kHz strobe in, the
   samples out, a wishbone read master on the SDRAM), but only the tick and a test tone. The FM engine of Ф2
   takes this module's place and keeps its tick.

   Ф2: the FM engine dx7_fm.v (128 voices x 6 operators) gives the samples; the test tone replaces them when on.
   The window (byte offset; src/fw/dx7_engine.h has the same map, src/sim/iss.cpp its model):
     0x1000 W CTRL: bit 0 run (the tick and its interrupt), bit 1 the test tone
     0x1004 W TICK: samples per tick, 1..65535 (default 64 = 750 Hz at 48 kHz)
     0x1008 W ACK:  any value: the interrupt of the last tick is taken
     0x100C R LATE: ticks that came while the one before was not acked yet
     0x1010 R SMP:  48 kHz strobes since reset
     0x1014 R STAT: bit 0 the interrupt, bit 2 run
     0x1020 W CADR / 0x1024 W CDAT / 0x1028 W commit, R free entries / 0x102C W MIX shift / 0x1030 R {late, lost}:
       the FM engine's command queue (dx7_fm.v; src/fw/dx7_engine.h DX7C_*)
     0x1034 W RVB: bit 0 the reverb on; R: blocks the reverb did not finish in time (dx7_reverb.v)
     0x1038 W RVP: bits 14..0 the combs' feedback, 30..16 their damp1 (Q15) / 0x103C W RVW: the wet gain (Q15, 16 bits)
     0x1040..0x104C R PLAY: voices 32 w .. 32 w + 31 playing (Ф3; Dexed's isPlaying)
     0x1050..0x105C R PEAK: TG 2 w in bits 15..0, 2 w + 1 in 31..16: its level's peak (dx7_fm.v); W 0x1050: from now
   Ф3: the mix is stereo (gains per TG, DX7C_GL / GR / GS); the send sum (smp_s) goes to the reverb (dx7_reverb.v:
   its lines in the SDRAM, the port below), whose wet output is added to the mix (64 samples later).
   The tick: every TICK strobes while run (counted from the write of CTRL that starts it) the interrupt rises; ACK
   drops it. The test tone: a square wave of 64 samples a period (750 Hz), +-2048, both channels.
   SDRAM: the reverb's lines (dx7_reverb.v RVB_BASE). */
module dx7_engine (
	input  wire        clk,
	input  wire        reset,
	// the CPU: one-clock writes; reads combinational (cpu_q follows cpu_adr)
	input  wire        cpu_we,
	input  wire [12:2] cpu_adr,
	input  wire [31:0] cpu_dat,
	output reg  [31:0] cpu_q,
	output wire        irq,
	// the 48 kHz strobe (one clock) and the output
	input  wire        smp_stb,
	output reg  signed [15:0] pcm_l = 16'sd0,
	output reg  signed [15:0] pcm_r = 16'sd0,
	output reg         pcm_t = 1'b0,
	// the SDRAM: the reverb's lines
	output wire        m_cyc,
	output wire        m_we,
	output wire [24:2] m_adr,
	output wire [2:0]  m_cti,
	output wire [31:0] m_wdat,
	input  wire        m_ack,
	input  wire [31:0] m_dat
);

wire w_ctl  = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd0);
wire w_tick = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd1);
wire w_ack  = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd2);
wire w_cadr = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd8);
wire w_cdat = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd9);
wire w_cmt  = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd10);
wire w_mix  = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd11);
wire w_rvb  = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd13);
wire w_rvp  = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd14);
wire w_rvw  = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd15);
wire w_pclr = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd20);

// the FM engine (Ф2)
reg  [2:0]  mix_shift = 3'd3;
wire [9:0]  q_free;
wire [15:0] q_lost, fm_late;
wire signed [15:0] fm_l, fm_r;
wire signed [15:0] fm_s;
wire [127:0] fm_play, fm_peak;
wire        fm_wr;
reg         fm_wr_d = 1'b0;
dx7_fm fm (
	.clk(clk), .reset(reset),
	.cadr_we(w_cadr), .cdat_we(w_cdat), .commit_we(w_cmt), .cpu_dat(cpu_dat),
	.q_free(q_free), .q_lost(q_lost), .mix_shift(mix_shift),
	.smp_stb(smp_stb), .smp_l(fm_l), .smp_r(fm_r), .smp_s(fm_s), .play(fm_play), .peak(fm_peak), .peak_clr(w_pclr), .smp_wr(fm_wr), .late(fm_late),
	.dbg_stb(), .dbg_v(), .dbg_out()
);

// the reverb (Ф3)
reg rv_en = 1'b0;
reg [14:0] rv_fb = 15'd27525;
reg [14:0] rv_damp1 = 15'd6554;
reg [15:0] rv_wet = 16'd16384;
wire [15:0] rv_over;
wire rv_stb;
wire signed [15:0] rv_l;
wire signed [15:0] rv_r;
dx7_reverb reverb (
	.clk(clk), .reset(reset),
	.en(rv_en), .fb(rv_fb), .damp1(rv_damp1), .wet(rv_wet), .overrun(rv_over),
	.smp_stb(fm_wr_d), .send(fm_s), .wet_stb(rv_stb), .wet_l(rv_l), .wet_r(rv_r),
	.m_cyc(m_cyc), .m_we(m_we), .m_adr(m_adr), .m_cti(m_cti), .m_wdat(m_wdat), .m_ack(m_ack), .m_dat(m_dat)
);
wire signed [16:0] mix_l = fm_l + rv_l, mix_r = fm_r + rv_r;
function signed [15:0] sat17(input signed [16:0] v);
	sat17 = (v[16] == v[15]) ? v[15:0] : v[16] ? -16'sd32768 : 16'sd32767;
endfunction

reg run = 1'b0, tone = 1'b0, pending = 1'b0;
reg [15:0] tick_len = 16'd64, tick_cnt = 16'd0;
reg [31:0] late = 32'd0, nsmp = 32'd0;
reg [5:0] ph = 6'd0;

assign irq = run & pending;

always @(*)
	case (cpu_adr[6:2])
	5'd3: cpu_q = late;
	5'd4: cpu_q = nsmp;
	5'd5: cpu_q = { 29'd0, run, 1'b0, irq };
	5'd10: cpu_q = { 22'd0, q_free };
	5'd12: cpu_q = { fm_late, q_lost };
	5'd13: cpu_q = { 16'd0, rv_over };
	5'd16: cpu_q = fm_play[31:0];
	5'd17: cpu_q = fm_play[63:32];
	5'd18: cpu_q = fm_play[95:64];
	5'd19: cpu_q = fm_play[127:96];
	5'd20: cpu_q = fm_peak[31:0];
	5'd21: cpu_q = fm_peak[63:32];
	5'd22: cpu_q = fm_peak[95:64];
	5'd23: cpu_q = fm_peak[127:96];
	default: cpu_q = 32'd0;
	endcase

always @(posedge clk)
	if (reset) begin
		run <= 1'b0; tone <= 1'b0; pending <= 1'b0; tick_len <= 16'd64; tick_cnt <= 16'd0;
		late <= 32'd0; nsmp <= 32'd0; ph <= 6'd0; rv_en <= 1'b0;
	end else begin
		if (w_tick) tick_len <= (cpu_dat[15:0] == 16'd0) ? 16'd1 : cpu_dat[15:0];
		if (w_ctl) begin
			run <= cpu_dat[0]; tone <= cpu_dat[1];
			if (cpu_dat[0] && !run) begin tick_cnt <= 16'd0; pending <= 1'b0; end
		end
		if (w_ack) pending <= 1'b0;
		if (w_mix) mix_shift <= cpu_dat[2:0];
		if (w_rvb) rv_en <= cpu_dat[0];
		if (w_rvp) begin rv_fb <= cpu_dat[14:0]; rv_damp1 <= cpu_dat[30:16]; end
		if (w_rvw) rv_wet <= cpu_dat[15:0];
		// the sample out when the engine's pass is done (fm_smp follows fm_wr by a clock) and the reverb has added
		// its wet sample (3 clocks)
		fm_wr_d <= fm_wr;
		if (rv_stb) begin
			pcm_l <= tone ? (ph[5] ? -16'sd2048 : 16'sd2048) : sat17(mix_l);
			pcm_r <= tone ? (ph[5] ? -16'sd2048 : 16'sd2048) : sat17(mix_r);
			pcm_t <= ~pcm_t;
		end
		if (smp_stb) begin
			nsmp <= nsmp + 32'd1;
			ph <= ph + 6'd1;
			if (run) begin
				if (tick_cnt + 16'd1 >= tick_len) begin
					tick_cnt <= 16'd0;
					if (pending && !w_ack) late <= late + 32'd1;
					pending <= 1'b1;
				end else
					tick_cnt <= tick_cnt + 16'd1;
			end
		end
	end

endmodule
