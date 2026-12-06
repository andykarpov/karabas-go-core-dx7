`timescale 1ns / 1ps
`default_nettype none
/* dx7_fm.v - the FM engine of the DX7 core (Ф2, docs/PLAN.md «Устройство RTL-движка»): 128 voices x 6 operators.
   Its C model is src/sim/engine/dx7_eng.c; the two give the same samples bit for bit on the same command tape
   (src/sim/tb_fm.cpp); the model's parts are bit for bit with Dexed's EngineMkI / Env / Freqlut at N = 1, 48 kHz.

   The pass: at a 48 kHz strobe, 768 slots, one a clock, slot = {op, voice} (op 0 = DX7 op6): first op 0 of all the
   voices, then op 1, ... A voice's buses are read and written once per op pass: 128 clocks apart, longer than the
   pipeline (14 stages), so no hazard. Per slot:
     S1      the slot's configuration and state (block RAM), the voice's configuration
     S2..S6  the envelope step (Env::getsample: up to two advances), the state written at S6
     S6..S10 the amplitude modulation (level - level * pt >> 24), op off -> 0, the gain (16384 - level >> 14)
     S2..S8  the frequency: logfreq = base pitch + TG pitch base (+ voice pitch EG + TG LFO pitch for ratio ops),
             Freqlut (one table word: lut + step), the phase step; phase / previous gain written at S10
     S10     the routing of EngineMkI::render: gate (previous or current gain under ENV_MAX - 100), buses with
             "has contents", feedback, the algorithm 4 / 6 chains (op6 -> op5 (-> op4) with feedback on), alg 32
     S11..S14 the operator kernel (mkiSin: sin log table + gain, exp table, shift), the voice state written at S14,
             op 1's output into the mix (Dexed's per-voice clip to int16)
     X1      Ф6-3 the voice's int16 into its TG's sum (X); during the next pass the TG filter (F, the microprogram
             of src/tools/mkfilt.py, as src/sim/engine/dx7_filt.c) filters each TG's sum and mixes it with the TG's
             gains (left, right, reverb send; 17 bits, 32768 = 1); >> mix_shift, clipped to int16 (one sample later)
   Ф3 play: per voice, Dexed's Dx7Note::isPlaying (a carrier = OUT_BUS_ADD in the algorithm table, whose envelope is
   not done (ix < 4) or has L4 > 0), on the state read at S1 (before the step of the pass); a 128-bit shift chain
   over the 6 op segments at S10, copied to play after the last slot.
   The commands (src/fw/dx7_engine.h DX7C_*): every write of the CPU goes into a queue {address 14, data 32} of
   512; after a pass the engine applies the batches whose commit marker was in the queue at its end. Key on / off
   run 6 slots of the voice through the envelope stages (init: Env::init's advance(0); off: advance(3)). The next
   pass waits for the queue work (a strobe is kept; LATE counts strobes that came while one was still waiting). */
module dx7_fm (
	input  wire        clk,
	input  wire        reset,
	// the CPU
	input  wire        cadr_we,       // the command address
	input  wire        cdat_we,       // push {address, data}, address + 1
	input  wire        commit_we,     // push the commit marker
	input  wire [31:0] cpu_dat,
	output wire [9:0]  q_free,        // free entries
	output reg  [15:0] q_lost = 16'd0,
	input  wire [2:0]  mix_shift,
	// the samples
	input  wire        smp_stb,
	output reg  signed [15:0] smp_l = 16'sd0,
	output reg  signed [15:0] smp_r = 16'sd0,
	output reg  signed [15:0] smp_s = 16'sd0,   // the reverb send
	output reg  [127:0] play = 128'd0,          // bit v: voice v playing (the last pass)
	output wire [127:0] peak,                    // TG t at 16 t: the peak of its |left| / |right| (after the gains, >> mix_shift)
	input  wire        peak_clr,                 // since this pulse
	output reg         smp_wr = 1'b0, // one clock with a new smp
	output reg  [15:0] late = 16'd0,
	// the voices of each pass (the testbench)
	output reg         dbg_stb = 1'b0,
	output reg  [6:0]  dbg_v = 7'd0,
	output reg  signed [15:0] dbg_out = 16'sd0
);

localparam [1:0] M_PASS = 2'd0, M_KEYON = 2'd1, M_KEYOFF = 2'd2;

// ------------------------------------------------------------------ the queue
reg [45:0] q_mem [0:511];
reg [8:0]  q_wp = 9'd0, q_rp = 9'd0;
reg [9:0]  q_n = 10'd0;
reg [9:0]  q_commits = 10'd0;
reg [13:0] cadr = 14'd0;
reg [45:0] q_q;
wire       q_full = q_n == 10'd512;
wire       q_push = (cdat_we || commit_we) && !q_full;
wire [45:0] q_in = commit_we ? { 14'h3FFF, 32'd0 } : { cadr, cpu_dat };
wire       q_pop;                       // the CP takes the entry at q_rp (q_q holds it)
wire       q_pop_marker;
assign q_free = 10'd512 - q_n;
always @(posedge clk) begin
	if (q_push) q_mem[q_wp] <= q_in;
	q_q <= q_mem[q_rp];
end
always @(posedge clk) begin
	if (reset) begin
		q_wp <= 9'd0; q_rp <= 9'd0; q_n <= 10'd0; q_commits <= 10'd0; cadr <= 14'd0;
	end else begin
		if (cadr_we) cadr <= cpu_dat[13:0];
		else if (cdat_we && !q_full) cadr <= cadr + 14'd1;
		if ((cdat_we || commit_we) && q_full) q_lost <= q_lost + 16'd1;
		if (q_push) q_wp <= q_wp + 9'd1;
		if (q_pop) q_rp <= q_rp + 9'd1;
		q_n <= q_n + (q_push ? 10'd1 : 10'd0) - (q_pop ? 10'd1 : 10'd0);
		q_commits <= q_commits + ((q_push && commit_we) ? 10'd1 : 10'd0) - (q_pop_marker ? 10'd1 : 10'd0);
	end
end

// ------------------------------------------------------------------ the pass and the command processor
reg        pass = 1'b0;                 // issuing slots
reg [9:0]  pslot = 10'd0;
reg [4:0]  drain = 5'd0;                // clocks left until the last slot's state is written
reg        pend = 1'b0;                 // a strobe waits
localparam [2:0] C_IDLE = 3'd0, C_RD = 3'd1, C_GET = 3'd2, C_KEY = 3'd3, C_WAIT = 3'd4;
reg [2:0]  cst = C_IDLE;
reg [9:0]  ck = 10'd0;                  // the batches to apply
reg [2:0]  cop = 3'd0;                  // key: the op being issued
reg [6:0]  cv = 7'd0;
reg [1:0]  cmode = M_PASS;
reg        csync = 1'b0;
reg [3:0]  cwait = 4'd0;
assign     q_pop = cst == C_GET;
assign     q_pop_marker = q_pop && q_q[45:32] == 14'h3FFF;

// the issue (S0): the pass or a key slot of the CP
wire       i_v = pass || cst == C_KEY;
wire [9:0] i_s = pass ? pslot : { cop, cv };
wire [1:0] i_m = pass ? M_PASS : cmode;

// the CP's writes (one a clock)
reg        cw_cfg = 1'b0;   reg [1:0] cw_f = 2'd0;  reg [9:0] cw_s = 10'd0; reg [31:0] cw_d = 32'd0;
reg        cw_vc = 1'b0;    reg cw_pe = 1'b0;       reg [6:0] cw_v = 7'd0;
reg        cw_tg = 1'b0;    reg [2:0] cw_tf = 3'd0; reg [2:0] cw_t = 3'd0;
reg        cw_tfl = 1'b0;                           // the TG filter's coefficients (DX7C_TF)
reg        f_go = 1'b0;                             // a pass starts: the filter runs
reg        cw_sync_op = 1'b0;                       // st_op[i_s] <= 0 (key on with sync)
reg        cw_sync_v = 1'b0;                        // the voice's feedback <= 0

always @(posedge clk) begin
	cw_cfg <= 1'b0; cw_vc <= 1'b0; cw_pe <= 1'b0; cw_tg <= 1'b0; cw_tfl <= 1'b0; cw_sync_op <= 1'b0; cw_sync_v <= 1'b0;
	smp_wr <= 1'b0; f_go <= 1'b0;
	if (smp_stb) pend <= 1'b1;
	if (reset) begin
		pass <= 1'b0; drain <= 5'd0; pend <= 1'b0; cst <= C_IDLE;
	end else begin
		// the pass
		if (pass) begin
			pslot <= pslot[6:0] == 7'd127 ? { pslot[9:7] + 3'd1, 7'd0 } : pslot + 10'd1;
			if (pslot == { 3'd5, 7'd127 }) begin pass <= 1'b0; drain <= 5'd19; end
		end else if (drain != 5'd0) begin
			drain <= drain - 5'd1;
			if (drain == 5'd1) begin
				smp_wr <= 1'b1;
				if (q_commits != 10'd0) begin ck <= q_commits; cst <= C_RD; end
			end
		end else if (cst == C_IDLE && (pend || smp_stb)) begin
			if (pend && smp_stb) late <= late + 16'd1;
			pend <= 1'b0;
			pass <= 1'b1;
			pslot <= 10'd0;
			f_go <= 1'b1;                                                   // the filter of the last pass's sums
		end
		// the command processor (after a pass)
		case (cst)
		C_RD: cst <= C_GET;                         // q_q <= q_mem[q_rp]
		C_GET: begin
			cst <= C_RD;
			if (q_q[45:32] == 14'h3FFF) begin
				ck <= ck - 10'd1;
				if (ck == 10'd1) cst <= C_IDLE;
			end else if (q_q[45:32] < 14'h0C00) begin
				cw_cfg <= 1'b1; cw_s <= q_q[43:34]; cw_f <= q_q[33:32]; cw_d <= q_q[31:0];
			end else if (q_q[45:41] == 5'b01000) begin                          // 0x1000..0x11FF
				cw_v <= q_q[40:34]; cw_d <= q_q[31:0];
				cw_vc <= q_q[33:32] == 2'd0;
				cw_pe <= q_q[33:32] == 2'd1;
			end else if (q_q[45:38] == 8'h60) begin                             // 0x1800..0x183F
				cw_tg <= 1'b1; cw_t <= q_q[37:35]; cw_tf <= q_q[34:32]; cw_d <= q_q[31:0];
			end else if (q_q[45:38] == 8'h61) begin                             // 0x1840..0x187F
				cw_tfl <= 1'b1; cw_t <= q_q[37:35]; cw_tf <= q_q[34:32]; cw_d <= q_q[31:0];
			end else if (q_q[45:40] == 6'b100000) begin                         // 0x2000..0x20FF
				cmode <= q_q[39] ? M_KEYOFF : M_KEYON;
				csync <= !q_q[39] && q_q[0];
				cv <= q_q[38:32];
				cop <= 3'd0;
				cst <= C_KEY;
			end
		end
		C_KEY: begin
			if (csync) begin cw_sync_op <= 1'b1; cw_s <= { cop, cv }; end
			if (cop == 3'd5) begin
				cst <= C_WAIT; cwait <= 4'd8;
				if (csync) begin cw_sync_v <= 1'b1; cw_v <= cv; end
			end
			cop <= cop + 3'd1;
		end
		C_WAIT: begin
			cwait <= cwait - 4'd1;
			if (cwait == 4'd1) cst <= C_RD;
		end
		default: ;
		endcase
	end
end

// ------------------------------------------------------------------ the RAMs
// slot configuration (CP writes) and state (pass / key writes), voice configuration and state
reg [27:0] r_rates  [0:767];
reg [27:0] r_levels [0:767];
reg [21:0] r_misc   [0:767];   // op on 21, mode 20, AMS 19..18, rate scaling 17..13, outlevel 12..0
reg [31:0] r_pitch  [0:767];
reg [54:0] r_env    [0:767];   // down 54, ix 53..51, static count 50..30, level 29..0
reg [39:0] r_op     [0:767];   // previous gain 39..24 (16 bits: AM with pt > 2^24 takes it past 16384), phase 23..0
reg [12:0] r_vcfg   [0:127];   // TG 12..10, feedback shift 9..5, algorithm 4..0
reg [31:0] r_penv   [0:127];
reg [153:0] r_vst   [0:127];   // chain 153, has 152..150, fb_y 149..120, fb_y0 119..90, out 89..60, bus2 59..30, bus1 29..0
reg [31:0] r_pbase  [0:7];
reg [31:0] r_lfop   [0:7];
reg [24:0] r_pt1    [0:7];
reg [24:0] r_pt2    [0:7];
reg [24:0] r_pt3    [0:7];
reg [16:0] r_gl     [0:7];
reg [16:0] r_gr     [0:7];
reg [16:0] r_gs     [0:7];

integer ii;
initial begin
	for (ii = 0; ii < 768; ii = ii + 1) begin
		r_rates[ii] = 28'd0; r_levels[ii] = 28'd0; r_misc[ii] = 22'd0; r_pitch[ii] = 32'd0;
		r_env[ii] = { 1'b0, 3'd4, 21'd0, 30'd0 }; r_op[ii] = 40'd0;
	end
	for (ii = 0; ii < 128; ii = ii + 1) begin r_vcfg[ii] = { 3'd0, 5'd16, 5'd0 }; r_penv[ii] = 32'd0; r_vst[ii] = 154'd0; end
	for (ii = 0; ii < 8; ii = ii + 1) begin r_pbase[ii] = 32'd0; r_lfop[ii] = 32'd0; r_pt1[ii] = 25'd0; r_pt2[ii] = 25'd0; r_pt3[ii] = 25'd0; r_gl[ii] = 17'd32768; r_gr[ii] = 17'd32768; r_gs[ii] = 17'd0; end
end

// S1 reads
reg [27:0] s1_rates, s1_levels;
reg [21:0] s1_misc;
reg [31:0] s1_pitch;
reg [54:0] s1_env;
reg [39:0] s1_op;
reg [12:0] s1_vcfg;
reg [31:0] s1_penv;
always @(posedge clk) begin
	if (cw_cfg && cw_f == 2'd0) r_rates[cw_s] <= cw_d[27:0];
	s1_rates <= r_rates[i_s];
end
always @(posedge clk) begin
	if (cw_cfg && cw_f == 2'd1) r_levels[cw_s] <= cw_d[27:0];
	s1_levels <= r_levels[i_s];
end
always @(posedge clk) begin
	if (cw_cfg && cw_f == 2'd2) r_misc[cw_s] <= cw_d[21:0];
	s1_misc <= r_misc[i_s];
end
always @(posedge clk) begin
	if (cw_cfg && cw_f == 2'd3) r_pitch[cw_s] <= cw_d;
	s1_pitch <= r_pitch[i_s];
end
always @(posedge clk) begin
	if (cw_vc) r_vcfg[cw_v] <= cw_d[12:0];
	s1_vcfg <= r_vcfg[i_s[6:0]];
end
always @(posedge clk) begin
	if (cw_pe) r_penv[cw_v] <= cw_d;
	s1_penv <= r_penv[i_s[6:0]];
end
always @(posedge clk)
	if (cw_tg) case (cw_tf)
		3'd0: r_pbase[cw_t] <= cw_d;
		3'd1: r_lfop[cw_t] <= cw_d;
		3'd2: r_pt1[cw_t] <= cw_d[24:0];
		3'd3: r_pt2[cw_t] <= cw_d[24:0];
		3'd4: r_pt3[cw_t] <= cw_d[24:0];
		default: ;
	endcase
always @(posedge clk) if (cw_tg && cw_tf == 3'd5) r_gl[cw_t] <= cw_d[16:0];
always @(posedge clk) if (cw_tg && cw_tf == 3'd6) r_gr[cw_t] <= cw_d[16:0];
always @(posedge clk) if (cw_tg && cw_tf == 3'd7) r_gs[cw_t] <= cw_d[16:0];

reg        s1_v = 1'b0;
reg [9:0]  s1_s = 10'd0;
reg [1:0]  s1_m = 2'd0;
always @(posedge clk) begin s1_v <= i_v; s1_s <= i_s; s1_m <= i_m; end

// the slot, its mode and the configuration down the stages
reg        s2_v, s3_v, s4_v, s5_v, s6_v, s7_v, s8_v, s9_v, s10_v, s11_v, s12_v, s13_v, s14_v;
reg [9:0]  s2_s, s3_s, s4_s, s5_s, s6_s, s7_s, s8_s, s9_s, s10_s, s11_s, s12_s, s13_s, s14_s;
reg [1:0]  s2_m, s3_m;
reg        s4_mp, s5_mp, s6_mp, s7_mp, s8_mp, s9_mp, s10_mp, s11_mp, s12_mp, s13_mp, s14_mp;
reg        s2_ply, s3_ply, s4_ply, s5_ply, s6_ply, s7_ply, s8_ply, s9_ply, s10_ply;   // the envelope not done or L4 > 0
wire       s3_m_pass = s3_m == M_PASS;
always @(posedge clk) begin
	s2_v <= s1_v; s3_v <= s2_v; s4_v <= s3_v; s5_v <= s4_v; s6_v <= s5_v; s7_v <= s6_v; s8_v <= s7_v;
	s9_v <= s8_v; s10_v <= s9_v; s11_v <= s10_v; s12_v <= s11_v; s13_v <= s12_v; s14_v <= s13_v;
	s2_s <= s1_s; s3_s <= s2_s; s4_s <= s3_s; s5_s <= s4_s; s6_s <= s5_s; s7_s <= s6_s; s8_s <= s7_s;
	s9_s <= s8_s; s10_s <= s9_s; s11_s <= s10_s; s12_s <= s11_s; s13_s <= s12_s; s14_s <= s13_s;
	s2_m <= s1_m; s3_m <= s2_m;
	s4_mp <= s3_m_pass; s5_mp <= s4_mp; s6_mp <= s5_mp; s7_mp <= s6_mp; s8_mp <= s7_mp; s9_mp <= s8_mp;
	s10_mp <= s9_mp; s11_mp <= s10_mp; s12_mp <= s11_mp; s13_mp <= s12_mp; s14_mp <= s13_mp;
	s2_ply <= s1_env[53:51] < 3'd4 || s1_levels[27:21] != 7'd0;
	s3_ply <= s2_ply; s4_ply <= s3_ply; s5_ply <= s4_ply; s6_ply <= s5_ply; s7_ply <= s6_ply; s8_ply <= s7_ply;
	s9_ply <= s8_ply; s10_ply <= s9_ply;
end

// ------------------------------------------------------------------ the envelope (S1..S6)
// S1: the segment after a static count runs out (or a key event), the configuration of it and the next
wire [29:0] e1_level = s1_env[29:0];
wire [20:0] e1_sc    = s1_env[50:30];
wire [2:0]  e1_ix    = s1_env[53:51];
wire        e1_down  = s1_env[54];
wire        e1_exp   = e1_sc == 21'd1;
reg  [2:0]  e1_a;
reg         e1_rec, e1_dn;
reg  [29:0] e1_lev;
reg  [20:0] e1_sck;
always @(*) begin
	e1_a = e1_ix; e1_rec = 1'b0; e1_dn = e1_down; e1_lev = e1_level;
	e1_sck = e1_sc != 21'd0 ? e1_sc - 21'd1 : 21'd0;
	case (s1_m)
	M_KEYON: begin e1_a = 3'd0; e1_rec = 1'b1; e1_dn = 1'b1; e1_lev = 30'd0; end
	M_KEYOFF: begin
		e1_sck = e1_sc;
		if (e1_down) begin e1_a = 3'd3; e1_rec = 1'b1; e1_dn = 1'b0; end
	end
	default: if (e1_exp) begin e1_a = e1_ix + 3'd1; e1_rec = 1'b1; end
	endcase
end
function [6:0] fld;   // field k of 4 x 7 bits (k 4..7: 0)
	input [27:0] w;
	input [2:0] k;
	case (k)
	3'd0: fld = w[6:0];
	3'd1: fld = w[13:7];
	3'd2: fld = w[20:14];
	3'd3: fld = w[27:21];
	default: fld = 7'd0;
	endcase
endfunction
reg [6:0]  s2_ra, s2_la, s2_rb, s2_lb;
reg [2:0]  s2_a;
reg        s2_rec, s2_dn, s2_l0z;
reg [29:0] s2_lev;
reg [20:0] s2_sck;
reg [12:0] s2_ol;
reg [4:0]  s2_rs;
always @(posedge clk) begin
	s2_ra <= fld(s1_rates, e1_a);
	s2_la <= fld(s1_levels, e1_a);
	s2_rb <= fld(s1_rates, e1_a + 3'd1);
	s2_lb <= fld(s1_levels, e1_a + 3'd1);
	s2_a <= e1_a; s2_rec <= e1_rec; s2_dn <= e1_dn; s2_lev <= e1_lev; s2_sck <= e1_sck;
	s2_l0z <= s1_levels[6:0] == 7'd0;
	s2_ol <= s1_misc[12:0]; s2_rs <= s1_misc[17:13];
end
// S2: target, inc and static count of segments a and a + 1
wire [7:0] so_a, so_b;
dx7_rom_scaleout rso_a (.a(s2_la), .q(so_a));
dx7_rom_scaleout rso_b (.a(s2_lb), .q(so_b));
wire signed [15:0] ta_x = $signed({ 2'd0, so_a[7:1], 6'd0 }) + $signed({ 3'd0, s2_ol }) - 16'sd4256;
wire signed [15:0] tb_x = $signed({ 2'd0, so_b[7:1], 6'd0 }) + $signed({ 3'd0, s2_ol }) - 16'sd4256;
wire [13:0] ta14 = ta_x < 16'sd16 ? 14'd16 : ta_x[13:0];
wire [13:0] tb14 = tb_x < 16'sd16 ? 14'd16 : tb_x[13:0];
wire [29:0] ta = { ta14, 16'd0 };
wire [29:0] tb = { tb14, 16'd0 };
wire [12:0] r41 = { s2_ra, 5'd0 } + { 3'd0, s2_ra, 3'd0 } + { 6'd0, s2_ra };   // rate * 41
wire [7:0]  qr  = { 1'b0, r41[12:6] } + { 3'd0, s2_rs };
wire [5:0]  qra = qr > 8'd63 ? 6'd63 : qr[5:0];
wire [19:0] inc_a;
dx7_rom_inc rinc (.a(qra), .q(inc_a));
wire [7:0]  sra_x = { 1'b0, s2_ra } + { 3'd0, s2_rs };
wire [7:0]  srb_x = { 1'b0, s2_rb } + { 3'd0, s2_rs };
wire [6:0]  sra = sra_x > 8'd99 ? 7'd99 : sra_x[6:0];
wire [6:0]  srb = srb_x > 8'd99 ? 7'd99 : srb_x[6:0];
wire [20:0] st_a, st_b;
wire [16:0] st_att;
dx7_rom_static rst_a (.a(sra), .q(st_a));
dx7_rom_static rst_b (.a(srb), .q(st_b));
dx7_rom_static_att rst_t (.a(sra), .q(st_att));
reg [29:0] s3_ta, s3_tb, s3_lev;
reg [19:0] s3_ia;
reg [20:0] s3_sa, s3_sb, s3_sck;
reg [2:0]  s3_a;
reg        s3_rec, s3_dn, s3_l0z;
always @(posedge clk) begin
	s3_ta <= ta; s3_tb <= tb; s3_ia <= inc_a;
	s3_sa <= (sra < 7'd77 && s2_a == 3'd0 && s2_l0z) ? { 4'd0, st_att } : st_a;
	s3_sb <= st_b;
	s3_a <= s2_a; s3_rec <= s2_rec; s3_dn <= s2_dn; s3_lev <= s2_lev; s3_sck <= s2_sck; s3_l0z <= s2_l0z;
end
// S3: the static count of advance(a); the step: rising / falling, the multiply of the rise
localparam [29:0] JUMP = 30'd1716 << 16;
wire        e3_in  = s3_a < 3'd4;
wire [20:0] e3_sc  = s3_rec ? ((e3_in && (s3_ta == s3_lev || (s3_a == 3'd0 && s3_l0z))) ? s3_sa : 21'd0) : s3_sck;
wire [29:0] e3_lj  = s3_lev < JUMP ? JUMP : s3_lev;
wire signed [31:0] e3_kx = 32'sd285212672 - $signed({ 2'd0, e3_lj });     // (17 << 24) - lj
reg         s4_act, s4_rise, s4_teqb, s4_dn;
reg  signed [5:0] s4_k;
reg  [29:0] s4_lj, s4_ta, s4_lev;
reg  [19:0] s4_ia;
reg  [20:0] s4_sc, s4_sb;
reg  [2:0]  s4_a;
always @(posedge clk) begin
	s4_act <= s3_m_pass && (s3_a < 3'd3 || (s3_a == 3'd3 && !s3_dn)) && e3_sc == 21'd0;
	s4_rise <= s3_ta > s3_lev;
	s4_teqb <= s3_tb == s3_ta;
	s4_k <= e3_kx[29:24];
	s4_lj <= e3_lj; s4_ta <= s3_ta; s4_lev <= s3_lev; s4_ia <= s3_ia; s4_sc <= e3_sc; s4_sb <= s3_sb;
	s4_a <= s3_a; s4_dn <= s3_dn;
end
// S4: the products; S5: the new level, a second advance when it reaches the target
reg  signed [26:0] s5_prod;
reg  signed [31:0] s5_lf;
reg         s5_act, s5_rise, s5_teqb, s5_dn;
reg  [29:0] s5_lj, s5_ta, s5_lev;
reg  [20:0] s5_sc, s5_sb;
reg  [2:0]  s5_a;
always @(posedge clk) begin
	s5_prod <= s4_k * $signed({ 1'b0, s4_ia });
	s5_lf <= $signed({ 2'd0, s4_lev }) - $signed({ 12'd0, s4_ia });
	s5_act <= s4_act; s5_rise <= s4_rise; s5_teqb <= s4_teqb; s5_dn <= s4_dn;
	s5_lj <= s4_lj; s5_ta <= s4_ta; s5_lev <= s4_lev; s5_sc <= s4_sc; s5_sb <= s4_sb; s5_a <= s4_a;
end
wire signed [31:0] e5_lr = $signed({ 2'd0, s5_lj }) + s5_prod;
wire        e5_reach = s5_rise ? (e5_lr >= $signed({ 2'd0, s5_ta })) : (s5_lf <= $signed({ 2'd0, s5_ta }));
wire [29:0] e5_new = !s5_act ? s5_lev : e5_reach ? s5_ta : s5_rise ? e5_lr[29:0] : s5_lf[29:0];
wire        e5_adv = s5_act && e5_reach;
wire [2:0]  e5_ix  = e5_adv ? s5_a + 3'd1 : s5_a;
wire [20:0] e5_sc  = e5_adv ? ((s5_a + 3'd1 < 3'd4 && s5_teqb) ? s5_sb : 21'd0) : s5_sc;
reg  [29:0] s6_lev;
always @(posedge clk) begin
	if (s5_v) r_env[s5_s] <= { s5_dn, e5_ix, e5_sc, e5_new };
	s1_env <= r_env[i_s];
end
always @(posedge clk) s6_lev <= e5_new;

// ------------------------------------------------------------------ AM and the gain (S6..S10)
// the TG's values (S1 -> S2)
wire [2:0]  t1 = s1_vcfg[12:10];
reg  [31:0] s2_pbase, s2_lfop;
reg  [24:0] s2_pt;
always @(posedge clk) begin
	s2_pbase <= r_pbase[t1];
	s2_lfop <= r_lfop[t1];
	case (s1_misc[19:18])
	2'd1: s2_pt <= r_pt1[t1];
	2'd2: s2_pt <= r_pt2[t1];
	2'd3: s2_pt <= r_pt3[t1];
	default: s2_pt <= 25'd0;
	endcase
end
reg [24:0] s3_pt, s4_pt, s5_pt, s6_pt;
reg        s2_on, s3_on, s4_on, s5_on, s6_on, s7_on, s8_on, s9_on;
always @(posedge clk) begin
	s3_pt <= s2_pt; s4_pt <= s3_pt; s5_pt <= s4_pt; s6_pt <= s5_pt;
	s2_on <= s1_misc[21]; s3_on <= s2_on; s4_on <= s3_on; s5_on <= s4_on; s6_on <= s5_on; s7_on <= s6_on;
	s8_on <= s7_on; s9_on <= s8_on;
end
reg  [29:0] s7_lev, s8_lev, s9_lev;
reg  [24:0] s7_pt;
// level * pt in 17 x 17 parts (one DSP48A1 each, registered at S8), summed at S9: the 30 x 25 product in one
// clock did not meet 75 MHz (a DSP cascade, -1.8 ns)
reg  [33:0] s8_ll, s8_hl, s8_lh;
reg  [20:0] s8_hh;
reg  [54:0] s9_pr;
reg  [15:0] s10_gain;
wire signed [31:0] e9_lam = $signed({ 2'd0, s9_lev }) - $signed({ 1'b0, s9_pr[54:24] });   // level - (level * pt >> 24)
wire signed [31:0] e9_l = s9_on ? e9_lam : 32'sd0;
always @(posedge clk) begin
	s7_lev <= s6_lev; s7_pt <= s6_pt;
	s8_ll <= s7_lev[16:0] * s7_pt[16:0];
	s8_hl <= s7_lev[29:17] * s7_pt[16:0];
	s8_lh <= s7_lev[16:0] * s7_pt[24:17];
	s8_hh <= s7_lev[29:17] * s7_pt[24:17];
	s8_lev <= s7_lev;
	s9_pr <= { 21'd0, s8_ll } + { 4'd0, s8_hl, 17'd0 } + { 4'd0, s8_lh, 17'd0 } + { s8_hh, 34'd0 };
	s9_lev <= s8_lev;
	s10_gain <= 16'd16384 - e9_l[29:14];
end

// ------------------------------------------------------------------ the frequency (S1..S8)
reg  signed [31:0] s2_lfa, s3_lf;
reg        s2_mode, s3_mode, s4_mode, s5_mode, s6_mode, s7_mode, s8_mode, s9_mode, s10_mode;
always @(posedge clk) begin
	s2_lfa <= $signed(s1_pitch) + (s1_misc[20] ? 32'sd0 : $signed(s1_penv));
	s2_mode <= s1_misc[20];
	s3_lf <= s2_lfa + $signed(s2_pbase) + (s2_mode ? 32'sd0 : $signed(s2_lfop));
	s3_mode <= s2_mode; s4_mode <= s3_mode; s5_mode <= s4_mode; s6_mode <= s5_mode; s7_mode <= s6_mode;
	s8_mode <= s7_mode; s9_mode <= s8_mode; s10_mode <= s9_mode;
end
wire [48:0] fq4;
dx7_rom_freq rfq (.clk(clk), .a(s3_lf[23:14]), .q(fq4));
reg  [13:0] s4_low;
reg  [7:0]  s4_hi, s5_hi, s6_hi, s7_hi;
reg  [29:0] s5_y0, s6_y0;
reg  [32:0] s6_dp;
reg  [18:0] s5_d;
reg  [13:0] s5_low;
reg  [29:0] s7_y;
reg  [23:0] s8_freq, s9_freq, s10_freq;
always @(posedge clk) begin
	s4_low <= s3_lf[13:0]; s4_hi <= s3_lf[31:24];
	s5_d <= fq4[48:30]; s5_y0 <= fq4[29:0]; s5_low <= s4_low; s5_hi <= s4_hi;
	s6_dp <= s5_d * s5_low; s6_y0 <= s5_y0; s6_hi <= s5_hi;
	s7_y <= s6_y0 + s6_dp[32:14]; s7_hi <= s6_hi;
	s8_freq <= s7_y >> (5'd20 - s7_hi[4:0]);
	s9_freq <= s8_freq; s10_freq <= s9_freq;
end
// note: s5 / s4 names of the S4 data path: fq4 is the ROM output in S4

// ------------------------------------------------------------------ the routing (S10) and the kernel (S11..S14)
reg  [39:0] s2_op, s3_op, s4_op, s5_op, s6_op, s7_op, s8_op, s9_op, s10_op;
reg  [12:0] s2_vc, s3_vc, s4_vc, s5_vc, s6_vc, s7_vc, s8_vc, s9_vc, s10_vc;
always @(posedge clk) begin
	s2_op <= s1_op; s3_op <= s2_op; s4_op <= s3_op; s5_op <= s4_op; s6_op <= s5_op; s7_op <= s6_op;
	s8_op <= s7_op; s9_op <= s8_op; s10_op <= s9_op;
	s2_vc <= s1_vcfg; s3_vc <= s2_vc; s4_vc <= s3_vc; s5_vc <= s4_vc; s6_vc <= s5_vc; s7_vc <= s6_vc;
	s8_vc <= s7_vc; s9_vc <= s8_vc; s10_vc <= s9_vc;
end
// the op state: written at S10 (phase + freq, the gain of this sample); key on with sync: zeros
always @(posedge clk) begin
	if (cw_sync_op) r_op[cw_s] <= 40'd0;
	else if (s10_v && s10_mp) r_op[s10_s] <= { s10_gain, s10_op[23:0] + s10_freq };
	s1_op <= r_op[i_s];
end
// the voice state: read at S9 for S10, written at S14
reg [153:0] s10_vs;
wire [153:0] w14_vs;
wire       w14_we = s14_v && s14_mp;
always @(posedge clk) begin
	if (cw_sync_v) r_vst[cw_v] <= 154'd0;
	else if (w14_we) r_vst[s14_s[6:0]] <= w14_vs;
	s10_vs <= r_vst[s9_s[6:0]];
end

// the algorithm flags (FmCore::algorithms; op 0 = op6)
function [7:0] aflags;
	input [4:0] al;
	input [2:0] op;
	reg [47:0] w;
	begin
		case (al)
		5'd0:  w = 48'hc1_11_11_14_01_14; 5'd1:  w = 48'h01_11_11_14_c1_14;
		5'd2:  w = 48'hc1_11_14_01_11_14; 5'd3:  w = 48'hc1_11_94_01_11_14;
		5'd4:  w = 48'hc1_14_01_14_01_14; 5'd5:  w = 48'hc1_94_01_14_01_14;
		5'd6:  w = 48'hc1_11_05_14_01_14; 5'd7:  w = 48'h01_11_c5_14_01_14;
		5'd8:  w = 48'h01_11_05_14_c1_14; 5'd9:  w = 48'h01_05_14_c1_11_14;
		5'd10: w = 48'hc1_05_14_01_11_14; 5'd11: w = 48'h01_05_05_14_c1_14;
		5'd12: w = 48'hc1_05_05_14_01_14; 5'd13: w = 48'hc1_05_11_14_01_14;
		5'd14: w = 48'h01_05_11_14_c1_14; 5'd15: w = 48'hc1_11_02_25_05_14;
		5'd16: w = 48'h01_11_02_25_c5_14; 5'd17: w = 48'h01_11_11_c5_05_14;
		5'd18: w = 48'hc1_14_14_01_11_14; 5'd19: w = 48'h01_05_14_c1_14_14;
		5'd20: w = 48'h01_14_14_c1_14_14; 5'd21: w = 48'hc1_14_14_14_01_14;
		5'd22: w = 48'hc1_14_14_01_14_04; 5'd23: w = 48'hc1_14_14_14_04_04;
		5'd24: w = 48'hc1_14_14_04_04_04; 5'd25: w = 48'hc1_05_14_01_14_04;
		5'd26: w = 48'h01_05_14_c1_14_04; 5'd27: w = 48'h04_c1_11_14_01_14;
		5'd28: w = 48'hc1_14_01_14_04_04; 5'd29: w = 48'h04_c1_11_14_04_04;
		5'd30: w = 48'hc1_14_04_04_04_04; default: w = 48'hc4_04_04_04_04_04;
		endcase
		case (op)
		3'd0: aflags = w[47:40]; 3'd1: aflags = w[39:32]; 3'd2: aflags = w[31:24];
		3'd3: aflags = w[23:16]; 3'd4: aflags = w[15:8];  default: aflags = w[7:0];
		endcase
	end
endfunction

wire [2:0]  r_opi  = s10_s[9:7];
wire [4:0]  r_alg  = s10_vc[4:0];
wire [4:0]  r_fb   = s10_vc[9:5];
wire        r_fbon = r_fb < 5'd16;
wire        r_ch46 = r_alg == 5'd3 || r_alg == 5'd5;
wire [7:0]  r_fl   = (r_opi == 3'd0 && r_ch46 && r_fbon) ? 8'hc4 : aflags(r_alg, r_opi);
wire        r_add  = r_fl[2];
// play (Dexed's isPlaying: the table's OUT_BUS_ADD, not the chain's override)
reg  [127:0] pl_sh = 128'd0;
wire [7:0]  r_flt  = aflags(r_alg, r_opi);
wire        p_new  = (r_opi != 3'd0 && pl_sh[127]) || (r_flt[2] && s10_ply);
always @(posedge clk)
	if (s10_v && s10_mp) begin
		pl_sh <= { pl_sh[126:0], p_new };
		if (s10_s == { 3'd5, 7'd127 }) play <= rev128({ pl_sh[126:0], p_new });   // voice 0 came first: bit 127
	end
function [127:0] rev128;
	input [127:0] x;
	integer k;
	for (k = 0; k < 128; k = k + 1) rev128[k] = x[127 - k];
endfunction
wire [1:0]  r_inb  = r_fl[5:4];
wire [1:0]  r_outb = r_fl[1:0];
wire        r_fbf  = r_fl[7:6] == 2'b11;
wire        r_first = r_opi == 3'd0;
wire        r_chain = !r_first && s10_vs[153];
wire        r_has0 = r_first ? 1'b1 : s10_vs[150];
wire        r_has1 = r_first ? 1'b0 : s10_vs[151];
wire        r_has2 = r_first ? 1'b0 : s10_vs[152];
wire signed [29:0] r_bus1 = s10_vs[29:0];
wire signed [29:0] r_bus2 = s10_vs[59:30];
wire signed [29:0] r_out  = r_first ? 30'sd0 : $signed(s10_vs[89:60]);
wire signed [29:0] r_y0   = s10_vs[119:90];
wire signed [29:0] r_y    = s10_vs[149:120];
wire [2:0]  r_nch  = r_alg == 5'd3 ? 3'd3 : 3'd2;
wire        r_inch = r_chain && r_opi >= 3'd1 && r_opi < r_nch;
wire [15:0] r_g1   = s10_op[39:24] == 16'd0 ? 16'd16383 : s10_op[39:24];
wire [15:0] r_g2   = s10_gain;
wire        r_gate = r_g1 <= 16'd16284 || r_g2 <= 16'd16284;
wire        r_hout = r_outb == 2'd0 ? r_has0 : r_outb == 2'd1 ? r_has1 : r_has2;
wire        r_hin  = r_inb == 2'd1 ? r_has1 : r_inb == 2'd2 ? r_has2 : 1'b0;
wire        r_ubus = r_inb != 2'd0 && r_hin;
wire        r_isfb = !r_ubus && r_fbf && r_fbon;
wire        r_cst  = !r_inch && r_gate && r_isfb && r_first && r_ch46;
wire [4:0]  r_fb2  = r_fb + 5'd2 > 5'd16 ? 5'd16 : r_fb + 5'd2;
wire [4:0]  r_sh   = (r_cst || r_alg == 5'd31) ? r_fb2 : r_fb;
wire signed [30:0] r_fbs = $signed(r_y0) + $signed(r_y);
wire signed [30:0] r_sfb = r_fbs >>> (r_sh + 5'd1);
wire signed [30:0] r_mod = r_inch ? r_bus1 : r_ubus ? (r_inb == 2'd1 ? r_bus1 : r_bus2) : r_isfb ? r_sfb : 31'sd0;

// the kernel: S11 the table index, S12 log + gain, S13 the exp table and the shift, S14 the output
wire [23:0] k_ph = s10_op[23:0] + r_mod[23:0];
reg  [9:0]  s11_ix;
reg         s11_sg, s12_sg, s13_sg;
reg  [15:0] s11_g, s12_g;
always @(posedge clk) begin
	s11_ix <= k_ph[22] ? ~k_ph[21:12] : k_ph[21:12];
	s11_sg <= k_ph[23];
	s11_g <= r_g2;
	s12_sg <= s11_sg; s12_g <= s11_g;
	s13_sg <= s12_sg;
end
wire [13:0] k_lg;
dx7_rom_sinlog rsl (.clk(clk), .a(s11_ix), .q(k_lg));      // S12
wire [15:0] k_e = { 2'd0, k_lg } + s12_g;
wire [11:0] k_ex;
dx7_rom_sinexp rse (.clk(clk), .a(~k_e[9:0]), .q(k_ex));    // S13
reg  [5:0]  s13_sh;
always @(posedge clk) s13_sh <= k_e[15:10];
wire [12:0] k_mant = { 1'b0, k_ex } + 13'd4096;
wire [12:0] k_r    = s13_sh > 6'd12 ? 13'd0 : k_mant >> s13_sh;
reg  signed [29:0] s14_y;
always @(posedge clk) s14_y <= s13_sg ? $signed({ ~{ 4'd0, k_r }, 13'd0 }) : $signed({ 4'd0, k_r, 13'd0 });

// the routing decisions down to S14
reg        c11_inch, c11_last, c11_cst, c11_gate, c11_addx, c11_add, c11_isfb, c11_first, c11_h0, c11_h1, c11_h2, c11_ch;
reg [1:0]  c11_outb;
reg [153:0] c11_vs;
reg        c12_inch, c12_last, c12_cst, c12_gate, c12_addx, c12_add, c12_isfb, c12_h0, c12_h1, c12_h2, c12_ch;
reg [1:0]  c12_outb;
reg [153:0] c12_vs;
reg        c13_inch, c13_last, c13_cst, c13_gate, c13_addx, c13_add, c13_isfb, c13_h0, c13_h1, c13_h2, c13_ch;
reg [1:0]  c13_outb;
reg [153:0] c13_vs;
reg        c14_inch, c14_last, c14_cst, c14_gate, c14_addx, c14_add, c14_isfb, c14_h0, c14_h1, c14_h2, c14_ch;
reg [2:0]  c11_tg, c12_tg, c13_tg, c14_tg;
reg [1:0]  c14_outb;
reg [153:0] c14_vs;
always @(posedge clk) begin
	c11_inch <= r_inch; c11_last <= r_inch && r_opi == r_nch - 3'd1; c11_cst <= r_cst; c11_gate <= r_gate;
	c11_addx <= r_add && r_hout; c11_add <= r_add; c11_isfb <= r_isfb; c11_outb <= r_outb;
	c11_h0 <= r_has0; c11_h1 <= r_has1; c11_h2 <= r_has2; c11_ch <= r_chain;
	c11_vs <= { s10_vs[153:90], r_out, s10_vs[59:0] };
	c11_tg <= s10_vc[12:10]; c12_tg <= c11_tg; c13_tg <= c12_tg; c14_tg <= c13_tg;
	{ c12_inch, c12_last, c12_cst, c12_gate, c12_addx, c12_add, c12_isfb, c12_outb, c12_h0, c12_h1, c12_h2, c12_ch, c12_vs } <=
		{ c11_inch, c11_last, c11_cst, c11_gate, c11_addx, c11_add, c11_isfb, c11_outb, c11_h0, c11_h1, c11_h2, c11_ch, c11_vs };
	{ c13_inch, c13_last, c13_cst, c13_gate, c13_addx, c13_add, c13_isfb, c13_outb, c13_h0, c13_h1, c13_h2, c13_ch, c13_vs } <=
		{ c12_inch, c12_last, c12_cst, c12_gate, c12_addx, c12_add, c12_isfb, c12_outb, c12_h0, c12_h1, c12_h2, c12_ch, c12_vs };
	{ c14_inch, c14_last, c14_cst, c14_gate, c14_addx, c14_add, c14_isfb, c14_outb, c14_h0, c14_h1, c14_h2, c14_ch, c14_vs } <=
		{ c13_inch, c13_last, c13_cst, c13_gate, c13_addx, c13_add, c13_isfb, c13_outb, c13_h0, c13_h1, c13_h2, c13_ch, c13_vs };
end

// S14: the new voice state
reg signed [29:0] w_bus1, w_bus2, w_out, w_y0, w_y, w_dst;
reg        w_h0, w_h1, w_h2, w_ch;
always @(*) begin
	w_bus1 = c14_vs[29:0]; w_bus2 = c14_vs[59:30]; w_out = c14_vs[89:60];
	w_y0 = c14_vs[119:90]; w_y = c14_vs[149:120];
	w_h0 = c14_h0; w_h1 = c14_h1; w_h2 = c14_h2; w_ch = c14_ch;
	w_dst = 30'sd0;
	if (c14_inch) begin
		if (c14_last) begin w_out = s14_y; w_y0 = c14_vs[149:120]; w_y = s14_y; end
		else w_bus1 = s14_y;
	end else if (c14_gate) begin
		if (c14_cst) begin
			w_bus1 = s14_y; w_ch = 1'b1;
		end else begin
			if (c14_isfb) begin w_y0 = c14_vs[149:120]; w_y = s14_y; end
			case (c14_outb)
			2'd0: w_dst = w_out;
			2'd1: w_dst = w_bus1;
			default: w_dst = w_bus2;
			endcase
			w_dst = c14_addx ? w_dst + s14_y : s14_y;
			case (c14_outb)
			2'd0: begin w_out = w_dst; w_h0 = 1'b1; end
			2'd1: begin w_bus1 = w_dst; w_h1 = 1'b1; end
			default: begin w_bus2 = w_dst; w_h2 = 1'b1; end
			endcase
		end
	end else if (!c14_add) begin
		case (c14_outb)
		2'd0: w_h0 = 1'b0;
		2'd1: w_h1 = 1'b0;
		default: w_h2 = 1'b0;
		endcase
	end
end
assign w14_vs = { w_ch, w_h2, w_h1, w_h0, w_y, w_y0, w_out, w_bus2, w_bus1 };

// the mix: op 1 (slot op 5) of each voice: Dexed's (out >> 4) clipped to +-2^24, >> 9
wire signed [25:0] m_v = w_out >>> 4;
wire signed [15:0] m_16 = m_v < -26'sd16777216 ? -16'sd32768 : m_v >= 26'sd16777216 ? 16'sd32767 : m_v[24:9];
// X1: the voice's int16 into its TG's sum (|128 voices| < 2^23); the filter's step 0 reads a sum and clears it (the
// filter runs at the start of a pass, the op 5 slots come at its end: never both in a clock)
reg         x1_v = 1'b0;
reg  [2:0]  x1_tg = 3'd0;
reg  signed [15:0] x1_m = 16'sd0;
reg  signed [23:0] f_x [0:7];
integer xi;
initial for (xi = 0; xi < 8; xi = xi + 1) f_x[xi] = 24'sd0;
always @(posedge clk) begin
	dbg_stb <= 1'b0;
	x1_v <= w14_we && s14_s[9:7] == 3'd5;
	x1_tg <= c14_tg;
	x1_m <= m_16;
	if (w14_we && s14_s[9:7] == 3'd5) begin dbg_stb <= 1'b1; dbg_v <= s14_s[6:0]; dbg_out <= m_16; end
end

// ------------------------------------------------------------------ Ф6-3 the TG filter (src/tools/mkfilt.py)
// Steps i = 0 .. F_N - 1, each over TG 0..7 (one a clock): a TG's next step is 8 clocks later, longer than the
// pipeline: F0 issue (two register reads: a step reads at most two of A, B, C, mkfilt.py), F1 the reads, F2 A - B,
// F3 / F4 the product (DSP), F5 the rounded shift, F6 + C, saturated; written at the end of F6.
`include "dx7_filt_prog.vh"
reg  [17:0] f_lpc [0:7], f_r24 [0:7], f_kk [0:7], f_comp [0:7];
reg  [7:0]  f_byp = 8'hFF;
reg  signed [17:0] f_h [0:7];
integer fi;
initial for (fi = 0; fi < 8; fi = fi + 1) begin f_lpc[fi] = 18'd0; f_r24[fi] = 18'd0; f_kk[fi] = 18'd0; f_comp[fi] = 18'd0; f_h[fi] = 18'sd0; end
always @(posedge clk) if (cw_tfl) case (cw_tf)
	3'd0: f_lpc[cw_t] <= cw_d[17:0];
	3'd1: f_r24[cw_t] <= cw_d[17:0];
	3'd2: f_kk[cw_t] <= cw_d[17:0];
	3'd3: f_comp[cw_t] <= cw_d[17:0];
	3'd4: f_byp[cw_t] <= cw_d[0];
	default: ;
endcase
// the registers: three copies (A, B, C reads), one write
reg  signed [31:0] f_ra [0:127], f_rb [0:127];   // two copies: the first read (A or C), the second (B or C)
initial for (fi = 0; fi < 128; fi = fi + 1) begin f_ra[fi] = 32'sd0; f_rb[fi] = 32'sd0; end
reg         f_run = 1'b0;
reg  [5:0]  f_i = 6'd0;
reg  [2:0]  f_t = 3'd0;
wire [24:0] f_w = f_prog(f_i);   // a 4, b 4, c 4, d 4, k 4, sh 2, cond 1, acc 2
always @(posedge clk) begin
	if (reset) f_run <= 1'b0;
	else if (f_go) begin f_run <= 1'b1; f_i <= 6'd0; f_t <= 3'd0; end
	else if (f_run) begin
		f_t <= f_t + 3'd1;
		if (f_t == 3'd7) begin
			f_i <= f_i + 6'd1;
			if (f_i == F_N - 1) f_run <= 1'b0;
		end
	end
end
// F0 -> F1
reg         f1_v = 1'b0, f1_xin = 1'b0, f1_az = 1'b0, f1_bz = 1'b0, f1_cz = 1'b0, f1_cb = 1'b0;
reg  signed [31:0] f1_a = 32'sd0, f1_b = 32'sd0, f1_x = 32'sd0;
reg  signed [17:0] f1_k = 18'sd0;
reg  [2:0]  f1_t = 3'd0;
reg  [3:0]  f1_d = 4'd0;
reg  [1:0]  f1_sh = 2'd0, f1_acc = 2'd0;
reg         f1_cond = 1'b0;
reg  signed [17:0] f_kmux;
always @(*) case (f_w[8:5])
	4'd0: f_kmux = F_K1;
	4'd1: f_kmux = F_K256;
	4'd2: f_kmux = F_K15;
	4'd3: f_kmux = F_K045;
	4'd4: f_kmux = F_KB;
	4'd5: f_kmux = F_KATAN;
	4'd6: f_kmux = f_lpc[f_t];
	4'd7: f_kmux = f_r24[f_t];
	4'd8: f_kmux = f_kk[f_t];
	4'd9: f_kmux = f_comp[f_t];
	4'd10: f_kmux = f_h[f_t];
	4'd11: f_kmux = { 1'b0, r_gl[f_t] };
	4'd12: f_kmux = { 1'b0, r_gr[f_t] };
	default: f_kmux = { 1'b0, r_gs[f_t] };
endcase
wire        f0_clr = f_run && f_w[24:21] == 4'd15;   // step 0 reads the sum (XIN)
always @(posedge clk) begin
	f1_v <= f_run;
	f1_a <= f_ra[{ f_t, f_w[24:21] != 4'd0 ? f_w[24:21] : f_w[16:13] }];
	f1_b <= f_rb[{ f_t, f_w[20:17] != 4'd0 ? f_w[20:17] : f_w[16:13] }];
	f1_az <= f_w[24:21] == 4'd0; f1_bz <= f_w[20:17] == 4'd0; f1_cz <= f_w[16:13] == 4'd0;
	f1_cb <= f_w[24:21] != 4'd0;                    // C comes on the second read (A takes the first)
	f1_xin <= f_w[24:21] == 4'd15;
	f1_x <= { { 8{ f_x[f_t][23] } }, f_x[f_t] };
	f1_k <= f_kmux;
	f1_t <= f_t; f1_d <= f_w[12:9]; f1_sh <= f_w[4:3]; f1_cond <= f_w[2]; f1_acc <= f_w[1:0];
	if (f0_clr) f_x[f_t] <= 24'sd0;
	else if (x1_v) f_x[x1_tg] <= f_x[x1_tg] + { { 8{ x1_m[15] } }, x1_m };
end
// F1 -> F2: A - B, saturated
wire signed [32:0] f1_df = (f1_xin ? f1_x : f1_az ? 32'sd0 : f1_a) - (f1_bz ? 32'sd0 : f1_b);
wire signed [31:0] f1_cv = f1_cz ? 32'sd0 : f1_cb ? f1_b : f1_a;
reg         f2_v = 1'b0, f2_cond = 1'b0;
reg  signed [31:0] f2_d = 32'sd0, f2_cv = 32'sd0, f3_cv = 32'sd0, f4_cv = 32'sd0;
reg  signed [17:0] f2_k = 18'sd0;
reg  [2:0]  f2_t = 3'd0;
reg  [3:0]  f2_dd = 4'd0;
reg  [1:0]  f2_sh = 2'd0, f2_acc = 2'd0;
// F2 -> F3 -> F4: the product
reg         f3_v = 1'b0, f4_v = 1'b0, f3_cond = 1'b0, f4_cond = 1'b0;
reg  signed [49:0] f3_m = 50'sd0, f4_m = 50'sd0;
reg  [2:0]  f3_t = 3'd0, f4_t = 3'd0;
reg  [3:0]  f3_dd = 4'd0, f4_dd = 4'd0;
reg  [1:0]  f3_sh = 2'd0, f4_sh = 2'd0, f3_acc = 2'd0, f4_acc = 2'd0;
// F4 -> F5: the rounded shift (away from zero at 15 / 17, to nearest at 23, exact at 0): one add, then the shift
reg  [22:0] f4_rnd;
always @(*) case (f4_sh)
	2'd0: f4_rnd = 23'd0;
	2'd1: f4_rnd = f4_m[49] ? 23'd0 : 23'd32767;
	2'd2: f4_rnd = f4_m[49] ? 23'd0 : 23'd131071;
	default: f4_rnd = 23'd4194304;
endcase
wire signed [50:0] f4_sum = f4_m + $signed({ 28'd0, f4_rnd });
reg  signed [50:0] f4_r;
always @(*) case (f4_sh)
	2'd0: f4_r = f4_sum;
	2'd1: f4_r = f4_sum >>> 15;
	2'd2: f4_r = f4_sum >>> 17;
	default: f4_r = f4_sum >>> 23;
endcase
reg         f5_v = 1'b0, f5_cond = 1'b0;
reg  signed [35:0] f5_q = 36'sd0;
reg  signed [31:0] f5_rc = 32'sd0;
reg  [2:0]  f5_t = 3'd0;
reg  [3:0]  f5_dd = 4'd0;
reg  [1:0]  f5_acc = 2'd0;
// F5 -> F6: + C, saturated
wire signed [36:0] f5_s = f5_q + f5_rc;
reg         f6_v = 1'b0;
reg  signed [31:0] f6_y = 32'sd0;
reg  [2:0]  f6_t = 3'd0;
reg  [3:0]  f6_dd = 4'd0;
wire signed [17:0] f6_h = f6_y[31:14];   // the atan term: s1 >> 14
// the mix (int16 units: |a TG| < 2^25, 8 TGs)
reg  signed [28:0] acc_l = 29'sd0, acc_r = 29'sd0, acc_s = 29'sd0;
reg  [24:0] f_pl [0:7];   // |left| of each TG (its right comes a step later)
reg         p1_v = 1'b0, p2_v = 1'b0;
reg  [2:0]  p1_tg = 3'd0, p2_tg = 3'd0;
reg  [24:0] p1_a = 25'd0;
reg  [15:0] p2_a = 16'd0;
wire [35:0] f5_abs = f5_q[35] ? -f5_q : f5_q;
wire [24:0] f5_a25 = |f5_abs[35:25] ? 25'h1FFFFFF : f5_abs[24:0];
always @(posedge clk) begin
	f2_v <= f1_v; f2_cond <= f1_cond; f2_k <= f1_k; f2_t <= f1_t; f2_dd <= f1_d; f2_sh <= f1_sh; f2_acc <= f1_acc;
	f2_cv <= f1_cv; f3_cv <= f2_cv; f4_cv <= f3_cv;
	f2_d <= f1_df > 33'sd2147483647 ? 32'sh7FFFFFFF : f1_df < -33'sd2147483648 ? 32'sh80000000 : f1_df[31:0];
	f3_v <= f2_v; f3_cond <= f2_cond; f3_t <= f2_t; f3_dd <= f2_dd; f3_sh <= f2_sh; f3_acc <= f2_acc;
	f3_m <= f2_d * f2_k;
	f4_v <= f3_v; f4_cond <= f3_cond; f4_t <= f3_t; f4_dd <= f3_dd; f4_sh <= f3_sh; f4_acc <= f3_acc;
	f4_m <= f3_m;
	f5_v <= f4_v; f5_cond <= f4_cond; f5_t <= f4_t; f5_dd <= f4_dd; f5_acc <= f4_acc;
	f5_q <= f4_r[35:0];
	f5_rc <= f4_cv;
	// F5: a mix step adds; a filter step (its condition: the TG's bypass) goes on
	f6_v <= f5_v && f5_acc == 2'd0 && f5_dd != 4'd15 && f5_dd != 4'd0 && (!f5_cond || f_byp[f5_t]);
	f6_t <= f5_t; f6_dd <= f5_dd;
	f6_y <= f5_s > 37'sd2147483647 ? 32'sh7FFFFFFF : f5_s < -37'sd2147483648 ? 32'sh80000000 : f5_s[31:0];
	p1_v <= 1'b0;
	if (f_go) begin acc_l <= 29'sd0; acc_r <= 29'sd0; acc_s <= 29'sd0; end
	else if (f5_v) case (f5_acc)
		2'd1: begin acc_l <= acc_l + f5_q[28:0]; f_pl[f5_t] <= f5_a25; end
		2'd2: begin acc_r <= acc_r + f5_q[28:0]; p1_v <= 1'b1; p1_tg <= f5_t; p1_a <= f5_a25 > f_pl[f5_t] ? f5_a25 : f_pl[f5_t]; end
		2'd3: acc_s <= acc_s + f5_q[28:0];
		default: ;
	endcase
	// F6: the write
	if (f6_v) begin
		if (f6_dd == 4'd14) f_h[f6_t] <= f6_h > 18'sd20480 ? 18'sd20480 : f6_h < -18'sd20480 ? -18'sd20480 : f6_h;
		else begin f_ra[{ f6_t, f6_dd }] <= f6_y; f_rb[{ f6_t, f6_dd }] <= f6_y; end
	end
	if (smp_wr) begin smp_l <= sat16(acc_l >>> mix_shift); smp_r <= sat16(acc_r >>> mix_shift); smp_s <= sat16(acc_s >>> mix_shift); end
end

// Ф4 the level of each TG (the meters): max(|left|, |right|) of its filtered sum >> mix_shift, compared with its peak
// (as dx7_eng.c)
reg  [15:0] pk [0:7];
integer pi;
initial for (pi = 0; pi < 8; pi = pi + 1) pk[pi] = 16'd0;
wire [24:0] p1_s = p1_a >> mix_shift;
always @(posedge clk) begin
	p2_v <= p1_v; p2_tg <= p1_tg; p2_a <= |p1_s[24:15] ? 16'hFFFF : { 1'b0, p1_s[14:0] };
	if (peak_clr) for (pi = 0; pi < 8; pi = pi + 1) pk[pi] <= 16'd0;
	else if (p2_v && p2_a > pk[p2_tg]) pk[p2_tg] <= p2_a;
end
genvar gi;
generate for (gi = 0; gi < 8; gi = gi + 1) begin : g_pk assign peak[gi * 16 +: 16] = pk[gi]; end endgenerate
function [15:0] sat16;
	input signed [28:0] x;
	sat16 = (!x[28] && (|x[27:15])) ? 16'h7FFF : (x[28] && !(&x[27:15])) ? 16'h8000 : x[15:0];
endfunction

endmodule
