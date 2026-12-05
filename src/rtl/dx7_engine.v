`timescale 1ns / 1ps
`default_nettype none
/* dx7_engine.v - Ф1 stand-in for the DX7 engine (docs/PLAN.md): the same place in dx7_soc as the voice engine of
   the FT2 core it replaces (CPU window 0x80001000..0x80002fff, external interrupt 0, the 48 kHz strobe in, the
   samples out, a wishbone read master on the SDRAM), but only the tick and a test tone. The FM engine of Ф2
   takes this module's place and keeps its tick.

   The window (byte offset; src/fw/dx7_engine.h has the same map, src/sim/iss.cpp its model):
     0x1000 W CTRL: bit 0 run (the tick and its interrupt), bit 1 the test tone
     0x1004 W TICK: samples per tick, 1..65535 (default 64 = 750 Hz at 48 kHz)
     0x1008 W ACK:  any value: the interrupt of the last tick is taken
     0x100C R LATE: ticks that came while the one before was not acked yet
     0x1010 R SMP:  48 kHz strobes since reset
     0x1014 R STAT: bit 0 the interrupt, bit 2 run
   The tick: every TICK strobes while run (counted from the write of CTRL that starts it) the interrupt rises; ACK
   drops it. The test tone: a square wave of 64 samples a period (750 Hz), +-2048, both channels.
   SDRAM: not used yet (m_cyc 0). */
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
	// the SDRAM (later: the reverb lines)
	output wire        m_cyc,
	output wire [24:2] m_adr,
	output wire [2:0]  m_cti,
	input  wire        m_ack,
	input  wire [31:0] m_dat
);

assign m_cyc = 1'b0;
assign m_adr = 23'd0;
assign m_cti = 3'd0;

wire w_ctl  = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd0);
wire w_tick = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd1);
wire w_ack  = cpu_we & cpu_adr[12] & (cpu_adr[11:2] == 10'd2);

reg run = 1'b0, tone = 1'b0, pending = 1'b0;
reg [15:0] tick_len = 16'd64, tick_cnt = 16'd0;
reg [31:0] late = 32'd0, nsmp = 32'd0;
reg [5:0] ph = 6'd0;

assign irq = run & pending;

always @(*)
	case (cpu_adr[4:2])
	3'd3: cpu_q = late;
	3'd4: cpu_q = nsmp;
	3'd5: cpu_q = { 29'd0, run, 1'b0, irq };
	default: cpu_q = 32'd0;
	endcase

always @(posedge clk)
	if (reset) begin
		run <= 1'b0; tone <= 1'b0; pending <= 1'b0; tick_len <= 16'd64; tick_cnt <= 16'd0;
		late <= 32'd0; nsmp <= 32'd0; ph <= 6'd0;
	end else begin
		if (w_tick) tick_len <= (cpu_dat[15:0] == 16'd0) ? 16'd1 : cpu_dat[15:0];
		if (w_ctl) begin
			run <= cpu_dat[0]; tone <= cpu_dat[1];
			if (cpu_dat[0] && !run) begin tick_cnt <= 16'd0; pending <= 1'b0; end
		end
		if (w_ack) pending <= 1'b0;
		if (smp_stb) begin
			nsmp <= nsmp + 32'd1;
			ph <= ph + 6'd1;
			pcm_l <= tone ? (ph[5] ? -16'sd2048 : 16'sd2048) : 16'sd0;
			pcm_r <= tone ? (ph[5] ? -16'sd2048 : 16'sd2048) : 16'sd0;
			pcm_t <= ~pcm_t;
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
