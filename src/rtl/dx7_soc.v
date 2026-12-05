`timescale 1ns / 1ps
`default_nettype none
/*
 dx7_soc.v

 The ft2-clone machine without the board glue: VexRiscv (rv32im, wishbone), the SDRAM (dx7_sdram), the SRAM
 as the frame window (dx7_sram), the MMIO registers, the loader. One clock (clk, 75 MHz). After mm_soc.v of
 core-maximite (the buses, the SDRAM owners, the loader); the keyboard and mouse registers after doom_soc.v.

 Memory map of the CPU (src/fw/mmio.h; the ISS src/sim/iss.cpp has the same map, so one ft2.bin runs in the
 ISS, in Verilator and on the board):
   0x00000000 the frame window (dx7_sram: 32-bit pixels, a byte each in the SRAM; 1 M pixels)
   0x10000000 SDRAM 32 MB (the program from 0)
   0x80000000 MMIO (uncached: VexRiscv IO range = bit 31), word registers:
     00 W  UART: a byte to the console (USB serial = port 0 of kg_mcu2); wait for STAT bit 0 = 0 first
     04 W  MARK: a measurement mark (the ISS prints its counters; here nothing)
     08 W  EXIT: the code (kept as dbg_exit, bit 8 set)
     0c R  CYCLES: clocks since reset (low 32)
     10 R  STAT: bit 0 the console output is full, bit 1 console input waiting, bit 2 MIDI waiting, bit 3 the DIN
           MIDI out fifo is full, bit 4 the USB MIDI out (kg_mcu2 PORT 2 to the mcu) is full
     14 R  UART_IN: the next byte from the console, 0xffffffff = none now (pops it)
     18 R  KBD0: kg_mcu2 KBD[31:0] = { key 3, key 2, key 1, modifiers } (the USB boot report)
     1c R  KBD1: { KBDN (reports seen) [7:0], key 6, key 5, key 4 }
     20 R  MOUSE: bits 31..24 buttons, 23..12 dy sum, 11..0 dx sum (signed 12 bit, saturated; reading clears
           them and takes the wheel sum into WHEEL)
     24 R  WHEEL: the wheel sum taken by the last MOUSE read (signed 12 bit)
     28 R  SW: the OSD switches (kg_mcu2 SW[31:0])
     2c R  FRAME: frames shown (the end of the picture, dx7_video frame_t)
     40 R  US_LO: microseconds since reset (low 32; the read takes the high word into US_HI)
     44 R  US_HI
     48 W  IDLE: the write is acked after the value in microseconds (the CPU sleeps)
     4c W  SHOT: (the ISS saves the frame; here nothing)
     50 W  FRAME_WAIT: the write is acked at the end of the next picture
     54 W  VBASE: the halfword address of the picture in the SRAM (dx7_video)
     58 W  CURSOR: bit 31 shown, 26..16 y, 10..0 x (signed: the top left of the 32 x 32 cursor in the picture)
     30 W  PAGE_W: bit 31 the SRAM page of the CPU accesses to the window words >= bits 21..2 (dx7_sram)
     34 W  PAGE_V: bit 31 the SRAM page the video shows for the rows >= bits 8..0 (dx7_video)
     3c W  MIDI_OUT: bits 7..0 a byte; bit 8: to the DIN MIDI out (MIDI_TX, 31250 baud, 64-byte fifo), bit 9: to
           USB MIDI (kg_mcu2 PORT 2 to the mcu: SysEx to the PC); a full one drops it (wait for STAT bits 3 / 4)
     38 R  MIDI_IN: the next byte of the USB MIDI keyboard, 0xffffffff = none now (pops it; kg_mcu2 PORT 2, held
           by its ready while the 64 bytes here are full)
           (Ф2: the pattern editor drawn into the hidden page, then shown: src/fw/kg_pat.c)
     60 W  SPI_DATA: a byte to send (starts it; ignored while busy)  R: bit 8 busy, 7..0 the byte received
     64 W  SPI_CS: the chip selects, active low (bit 0 = the SD2 card)  R: them
     68 W  SPI_DIV: the half period of SCK in clocks (75 MHz / (2 * (DIV + 1)))  R: it
           (spi_master.v of the xdemax player core: the SD2 slot belongs to the core, kg_mcu2 ENABLE_SD2 0)
   0x80000400 W the palette: entry i = word i, RGB in bits 23..0 (both copies: dx7_video, dx7_sram)
   0x80000800 W the cursor: 64 words of 16 pixels (dx7_video)
   0x80001000..0x80002fff the voice engine (Ф3, dx7_engine.v, src/fw/kg_vmix.h): the voice blocks, the controls
     from 0x80002000; its interrupt = external interrupt 0 of the CPU; it ends an IDLE / FRAME_WAIT early
     (the CPU takes the interrupt after the store; the firmware waits in loops)
 Instruction fetch: the SDRAM only (the program). The voice engine, the D and the I buses share the SDRAM (in
 this order), the owner keeps it to the last ack of its transaction (CTI 010 = more beats).
 The sound: the engine's samples (pcm_l / pcm_r, pcm_t toggles at each) by the 48 kHz toggle aud_t (clk_pix).

 Loader (kg_mcu2 LD_*, while the CPU is in reset): kind 0 (the ROMs of the .kg) to the SDRAM from 0, a byte
 per SDRAM write (byte select), ld_ready low while one is pending. The CPU is held in reset while anything
 loads and until the SDRAM is up.
*/
module dx7_soc #(
	parameter SDRAM_INIT_CLOCKS = 15'd16000,
	parameter US_DIV = 7'd75,             // clocks per microsecond
	parameter [31:0] RESET_VECTOR = 32'h10000000
) (
	input wire clk,
	input wire reset,                     // the whole machine (PLL, the Reset item)

	// loader (kg_mcu2)
	input wire [1:0] ld_kind,
	input wire ld_active,
	input wire [31:0] ld_addr,
	input wire [7:0] ld_data,
	input wire ld_wr,
	output wire ld_ready,

	// keyboard (the USB boot report), mouse, switches (kg_mcu2)
	input wire [55:0] kbd,
	input wire kbd_wr,
	input wire [7:0] ms_x,
	input wire [7:0] ms_y,
	input wire [7:0] ms_z,
	input wire [7:0] ms_b,
	input wire ms_wr,
	input wire [31:0] sw,

	// console = port 0 of kg_mcu2: bytes in (from the host) and out
	input wire [7:0] con_in_data,
	input wire con_in_wr,
	output wire con_in_ready,
	// the USB MIDI keyboard: the bytes of kg_mcu2 PORT 2 (Ф4)
	input wire [7:0] midi_in_data,
	input wire midi_in_wr,
	output wire midi_in_ready,
	output reg [7:0] con_out_data = 8'd0,
	output reg con_out_wr = 1'b0,
	input wire con_out_full,
	// MIDI out: the DIN serial line (MIDI_TX) and the bytes to kg_mcu2 PORT 2 (USB MIDI to the PC)
	output reg midi_tx = 1'b1,
	output reg [7:0] midi_usb_data = 8'd0,
	output reg midi_usb_wr = 1'b0,
	input wire midi_usb_full,

	// video: the SRAM read port, the registers, the frame toggle (clk_pix)
	input wire vid_req,
	input wire [20:0] vid_adr,
	input wire [8:0] vid_len,
	output wire vid_we,
	output wire [8:0] vid_wa,
	output wire [15:0] vid_wd,
	output wire vid_busy,
	output reg [20:0] vbase = 21'h2000,   // the frame of the firmware (FB_ADDR 0x10000 = pixel 0x4000)
	output reg pal_we = 1'b0,
	output reg [7:0] pal_a = 8'd0,
	output reg [23:0] pal_d = 24'd0,
	output reg cur_we = 1'b0,
	output reg [5:0] cur_a = 6'd0,
	output reg [31:0] cur_d = 32'd0,
	output reg signed [10:0] cur_x = 11'sd0,
	output reg signed [10:0] cur_y = 11'sd0,
	output reg cur_on = 1'b0,
	output reg vpage = 1'b0,
	output reg [8:0] vpage_row = 9'd480,
	input wire frame_t,
	// the sound: the 48 kHz toggle of the HDMI audio (clk_pix) in, the samples of the voice engine out
	input wire aud_t,
	output wire signed [15:0] pcm_l,
	output wire signed [15:0] pcm_r,
	output wire pcm_t,

	// the SPI bus: the SD2 card (spi_master.v)
	output wire spi_sck,
	output wire spi_mosi,
	input wire spi_miso,
	output wire spi_cs_n,

	output reg [8:0] dbg_exit = 9'd0,
	output wire cpu_run,

	// SDRAM pins (the top makes the tristate)
	output wire [12:0] sdr_a,
	output wire [1:0] sdr_ba,
	input wire [15:0] sdr_dq_i,
	output wire [15:0] sdr_dq_o,
	output wire [15:0] sdr_dq_oe_n,
	output wire [1:0] sdr_dqm,
	output wire sdr_ras_n,
	output wire sdr_cas_n,
	output wire sdr_we_n,

	// SRAM pins
	output wire [20:0] MA,
	input wire [15:0] MD_I,
	output wire [15:0] MD_O,
	output wire [15:0] MD_OE_N,
	output wire [1:0] MWR_N,
	output wire [1:0] MRD_N
);

// ------------------------------------------------------------------ reset / loader

wire sdram_ready;
reg cpu_reset = 1'b1;
assign cpu_run = ~cpu_reset;
always @(posedge clk)
	cpu_reset <= reset | ld_active | ~sdram_ready;

reg ld_pend = 1'b0;
reg [24:0] ld_a = 25'd0;
reg [7:0] ld_d = 8'd0;
assign ld_ready = ~ld_pend;

// the voice engine (its instance after the MMIO decode)
wire v_irq, v_cyc, v_we, v_ack;
wire [24:2] v_adr;
wire [2:0] v_cti;
wire [31:0] v_wdat;
wire [31:0] v_q;

// ------------------------------------------------------------------ CPU

wire i_cyc, i_stb, d_cyc, d_stb, d_we;
wire [29:0] i_adr, d_adr;
wire [31:0] d_dat_o;
wire [3:0] d_sel;
wire [2:0] i_cti, d_cti;
reg [31:0] i_dat_i, d_dat_i;
reg i_ack, d_ack;

VexRiscv cpu (
	.externalResetVector(RESET_VECTOR),
	.timerInterrupt(1'b0),
	.softwareInterrupt(1'b0),
	.externalInterruptArray({ 31'd0, v_irq }),
	.iBusWishbone_CYC(i_cyc),
	.iBusWishbone_STB(i_stb),
	.iBusWishbone_ACK(i_ack),
	.iBusWishbone_WE(),
	.iBusWishbone_ADR(i_adr),
	.iBusWishbone_DAT_MISO(i_dat_i),
	.iBusWishbone_DAT_MOSI(),
	.iBusWishbone_SEL(),
	.iBusWishbone_ERR(1'b0),
	.iBusWishbone_CTI(i_cti),
	.iBusWishbone_BTE(),
	.dBusWishbone_CYC(d_cyc),
	.dBusWishbone_STB(d_stb),
	.dBusWishbone_ACK(d_ack),
	.dBusWishbone_WE(d_we),
	.dBusWishbone_ADR(d_adr),
	.dBusWishbone_DAT_MISO(d_dat_i),
	.dBusWishbone_DAT_MOSI(d_dat_o),
	.dBusWishbone_SEL(d_sel),
	.dBusWishbone_ERR(1'b0),
	.dBusWishbone_CTI(d_cti),
	.dBusWishbone_BTE(),
	.clk(clk),
	.reset(cpu_reset)
);

wire d_req = d_cyc & d_stb;
wire i_req = i_cyc & i_stb;
wire d_io = d_adr[29];                      // 0x80000000
wire d_sd = ~d_io & d_adr[26];              // 0x10000000
wire d_sr = ~d_io & ~d_adr[26];

// ------------------------------------------------------------------ SDRAM and its owner

localparam [2:0] O_NONE = 3'd0, O_D = 3'd1, O_I = 3'd2, O_LD = 3'd3, O_V = 3'd4;
reg [2:0] own = O_NONE;
wire sd_ack;
wire [31:0] sd_dat;
reg sd_cyc, sd_we;
reg [3:0] sd_sel;
reg [24:2] sd_adr;
reg [2:0] sd_cti;
reg [31:0] sd_wdat;

always @(*) begin
	sd_cyc = 1'b0; sd_we = 1'b0; sd_sel = 4'hF; sd_adr = 23'd0; sd_cti = 3'd0; sd_wdat = 32'd0;
	case (own)
	O_D: begin sd_cyc = d_req; sd_we = d_we; sd_sel = d_sel; sd_adr = d_adr[22:0]; sd_cti = d_cti; sd_wdat = d_dat_o; end
	O_I: begin sd_cyc = i_req; sd_we = 1'b0; sd_sel = 4'hF; sd_adr = i_adr[22:0]; sd_cti = i_cti; end
	O_LD: begin sd_cyc = ld_pend; sd_we = 1'b1; sd_sel = 4'b0001 << ld_a[1:0]; sd_adr = ld_a[24:2]; sd_cti = 3'd0; sd_wdat = {4{ld_d}}; end
	O_V: begin sd_cyc = v_cyc; sd_we = v_we; sd_adr = v_adr; sd_cti = v_cti; sd_wdat = v_wdat; end
	default: ;
	endcase
end

// the owner: kept to the last ack of a transaction (an ack with CTI not 010)
always @(posedge clk) begin
	if (cpu_reset) begin
		own <= ld_pend ? O_LD : O_NONE;
		if (own == O_LD && sd_ack) own <= O_NONE;
	end else if (own == O_NONE) begin
		// the engine (the reverb's lines) last: it drops cyc between its transactions and has time
		if (d_req && d_sd) own <= O_D;
		else if (i_req) own <= O_I;
		else if (v_cyc) own <= O_V;
	end else if (sd_ack && sd_cti != 3'b010)
		own <= O_NONE;
end

dx7_sdram #(.INIT_CLOCKS(SDRAM_INIT_CLOCKS)) sdram (
	.clk(clk),
	.reset(reset),
	.ready(sdram_ready),
	.wb_cyc(sd_cyc), .wb_stb(sd_cyc), .wb_we(sd_we), .wb_sel(sd_sel), .wb_adr(sd_adr), .wb_cti(sd_cti),
	.wb_dat_i(sd_wdat), .wb_dat_o(sd_dat), .wb_ack(sd_ack),
	.sdr_a(sdr_a), .sdr_ba(sdr_ba), .sdr_dq_i(sdr_dq_i), .sdr_dq_o(sdr_dq_o), .sdr_dq_oe_n(sdr_dq_oe_n),
	.sdr_dqm(sdr_dqm), .sdr_ras_n(sdr_ras_n), .sdr_cas_n(sdr_cas_n), .sdr_we_n(sdr_we_n)
);

// ------------------------------------------------------------------ SRAM: the frame window

reg wpage = 1'b0;
reg [21:2] page_thr = 20'hFFFFF;

wire sr_ack;
wire [31:0] sr_dat;
dx7_sram sram (
	.clk(clk),
	.wb_cyc(d_req & d_sr & ~cpu_reset), .wb_stb(d_req & d_sr & ~cpu_reset), .wb_we(d_we), .wb_sel(d_sel),
	.wb_adr(d_adr[19:0]), .wb_cti(d_cti), .wb_dat_i(d_dat_o), .wb_dat_o(sr_dat), .wb_ack(sr_ack),
	.wpage(wpage), .page_thr(page_thr),
	.pal_we(pal_we), .pal_a(pal_a), .pal_d(pal_d),
	.vid_req(vid_req), .vid_adr(vid_adr), .vid_len(vid_len), .vid_we(vid_we), .vid_wa(vid_wa),
	.vid_wd(vid_wd), .vid_busy(vid_busy),
	.MA(MA), .MD_I(MD_I), .MD_O(MD_O), .MD_OE_N(MD_OE_N), .MWR_N(MWR_N), .MRD_N(MRD_N)
);

// ------------------------------------------------------------------ console input

// 256 bytes (the mcu port fifo holds 32 only)
reg [7:0] cin_mem [0:255];
reg [7:0] cin_w = 8'd0, cin_r = 8'd0;
wire cin_empty = cin_w == cin_r;
wire cin_full = (cin_w + 8'd1) == cin_r;
assign con_in_ready = ~cin_full;
reg [7:0] min_mem [0:63];
reg [5:0] min_w = 6'd0, min_r = 6'd0;
wire min_empty = min_w == min_r;
wire min_full = (min_w + 6'd1) == min_r;
assign midi_in_ready = ~min_full;

// ------------------------------------------------------------------ MIDI out (DIN): 31250 baud, 8N1

localparam MIDI_BIT = 12'd2400;               // 75 MHz / 31250
reg [7:0] mout_mem [0:63];
reg [5:0] mout_w = 6'd0, mout_r = 6'd0;
wire mout_empty = mout_w == mout_r;
wire mout_full = (mout_w + 6'd1) == mout_r;
reg [9:0] mtx_sh = 10'h3FF;                   // { stop, byte, start } shifted out from bit 0
reg [3:0] mtx_n = 4'd0;                       // bits left
reg [11:0] mtx_cnt = 12'd0;
always @(posedge clk) begin
	if (mtx_n == 4'd0) begin
		midi_tx <= 1'b1;
		if (!mout_empty) begin
			mtx_sh <= { 1'b1, mout_mem[mout_r], 1'b0 };
			mout_r <= mout_r + 6'd1;
			mtx_n <= 4'd10;
			mtx_cnt <= 12'd0;
		end
	end else begin
		midi_tx <= mtx_sh[0];
		if (mtx_cnt == MIDI_BIT - 12'd1) begin
			mtx_cnt <= 12'd0;
			mtx_sh <= { 1'b1, mtx_sh[9:1] };
			mtx_n <= mtx_n - 4'd1;
		end else
			mtx_cnt <= mtx_cnt + 12'd1;
	end
end

// ------------------------------------------------------------------ MMIO

reg [31:0] cycles = 32'd0;
reg io_ack = 1'b0;
reg [31:0] io_dat = 32'd0;
wire [11:0] io_off = { d_adr[9:0], 2'b00 };    // byte offset in the 4 KB window
reg [63:0] us = 64'd0;
reg [31:0] us_hi = 32'd0;
reg [6:0] us_div = 7'd0;
reg [7:0] kbd_n = 8'd0;
reg [31:0] frames = 32'd0;
wire frame_s;
kg_sync #(.W(1)) sync_frame (.clk(clk), .d(frame_t), .q(frame_s));
reg frame_p = 1'b0;
wire frame_now = frame_s != frame_p;

// the SPI master: written by the MMIO stage below (one-clock strobes)
reg spi_wr_dat = 1'b0, spi_wr_cs = 1'b0, spi_wr_div = 1'b0;
reg [15:0] spi_wd = 16'd0;
reg [3:0] spi_cs_r = 4'hF;
reg [15:0] spi_div_r = 16'd2;
wire [7:0] spi_rdat;
wire spi_busy;
wire [3:0] spi_cs4;
spi_master spi (
	.clk(clk), .reset(reset),
	.wr_dat(spi_wr_dat), .dat(spi_wd[7:0]), .wr_cs(spi_wr_cs), .cs_in(spi_wd[3:0]),
	.wr_div(spi_wr_div), .div_in(spi_wd),
	.miso(spi_miso), .rdat(spi_rdat), .busy(spi_busy), .sck(spi_sck), .mosi(spi_mosi), .cs_n(spi_cs4)
);
assign spi_cs_n = spi_cs4[0];

// mouse sums
function signed [11:0] sat_add(input signed [11:0] a, input [7:0] b);
	reg signed [12:0] s;
	begin
		s = { a[11], a } + { {5{b[7]}}, b };
		sat_add = (s > 13'sd2047) ? 12'sd2047 : (s < -13'sd2048) ? -12'sd2048 : s[11:0];
	end
endfunction
reg signed [11:0] ms_dx = 12'sd0, ms_dy = 12'sd0, ms_dz = 12'sd0, wheel = 12'sd0;
reg [7:0] ms_btn = 8'd0;

// the stalled writes: IDLE (microseconds left) and FRAME_WAIT
reg idle_on = 1'b0;
reg [31:0] idle_left = 32'd0;
reg fw_on = 1'b0;

// d_adr: word address; bit 29 = 0x80000000; the 0x1000 window = bit 10 of the word address
wire io_regs = d_adr[11:8] == 4'b0000;          // 0x000..0x3ff
wire io_pal = d_adr[11:8] == 4'b0001;           // 0x400..0x7ff
wire io_cur = d_adr[11:6] == 6'b001000;         // 0x800..0x8ff
wire v_win = d_adr[11:10] == 2'b01 || d_adr[11:10] == 2'b10;   // 0x1000..0x2fff: the voice engine
wire io_go = d_req && d_io && !io_ack && !idle_on && !fw_on && !cpu_reset;

wire aud_s;
kg_sync #(.W(1)) sync_aud (.clk(clk), .d(aud_t), .q(aud_s));
reg aud_p = 1'b0;
always @(posedge clk) aud_p <= aud_s;
dx7_engine engine (
	.clk(clk), .reset(cpu_reset),
	.cpu_we(io_go & d_we & v_win), .cpu_adr({ d_adr[11], d_adr[9:0] }), .cpu_dat(d_dat_o), .cpu_q(v_q), .irq(v_irq),
	.smp_stb(aud_s != aud_p), .pcm_l(pcm_l), .pcm_r(pcm_r), .pcm_t(pcm_t),
	.m_cyc(v_cyc), .m_we(v_we), .m_adr(v_adr), .m_cti(v_cti), .m_wdat(v_wdat), .m_ack(v_ack), .m_dat(sd_dat)
);
assign v_ack = (own == O_V) & sd_ack;

always @(posedge clk) begin
	io_ack <= 1'b0;
	con_out_wr <= 1'b0;
	midi_usb_wr <= 1'b0;
	spi_wr_dat <= 1'b0;
	spi_wr_cs <= 1'b0;
	spi_wr_div <= 1'b0;
	pal_we <= 1'b0;
	cur_we <= 1'b0;
	frame_p <= frame_s;
	if (frame_now) frames <= frames + 32'd1;

	if (cpu_reset) begin
		us <= 64'd0;
		us_div <= 7'd0;
		cycles <= 32'd0;
		idle_on <= 1'b0;
		fw_on <= 1'b0;
	end else begin
		cycles <= cycles + 32'd1;
		if (us_div == US_DIV - 7'd1) begin
			us_div <= 7'd0;
			us <= us + 64'd1;
			if (idle_on) begin
				if (idle_left <= 32'd1) begin idle_on <= 1'b0; io_ack <= 1'b1; end
				idle_left <= idle_left - 32'd1;
			end
		end else
			us_div <= us_div + 7'd1;
		if (fw_on && frame_now) begin fw_on <= 1'b0; io_ack <= 1'b1; end
		// the voice engine asks for a tick: the waits end now (the firmware loops)
		if ((idle_on || fw_on) && v_irq) begin idle_on <= 1'b0; fw_on <= 1'b0; io_ack <= 1'b1; end
	end

	if (midi_in_wr && !min_full) begin
		min_mem[min_w] <= midi_in_data;
		min_w <= min_w + 6'd1;
	end
	if (con_in_wr && !cin_full) begin
		cin_mem[cin_w] <= con_in_data;
		cin_w <= cin_w + 8'd1;
	end
	if (kbd_wr) kbd_n <= kbd_n + 8'd1;
	if (ms_wr) begin
		ms_dx <= sat_add(ms_dx, ms_x);
		ms_dy <= sat_add(ms_dy, ms_y);
		ms_dz <= sat_add(ms_dz, ms_z);
		ms_btn <= ms_b;
	end

	if (io_go) begin
		if (d_we) begin
			io_ack <= 1'b1;
			if (io_pal) begin
				pal_we <= 1'b1; pal_a <= d_adr[7:0]; pal_d <= d_dat_o[23:0];
			end else if (io_cur) begin
				cur_we <= 1'b1; cur_a <= d_adr[5:0]; cur_d <= d_dat_o;
			end else if (io_regs) begin
				case (io_off[7:0])
					8'h00: if (!con_out_full) begin con_out_data <= d_dat_o[7:0]; con_out_wr <= 1'b1; end
					8'h08: dbg_exit <= { 1'b1, d_dat_o[7:0] };
					8'h3c: begin
						if (d_dat_o[8] && !mout_full) begin mout_mem[mout_w] <= d_dat_o[7:0]; mout_w <= mout_w + 6'd1; end
						if (d_dat_o[9] && !midi_usb_full) begin midi_usb_data <= d_dat_o[7:0]; midi_usb_wr <= 1'b1; end
					end
					8'h48: if (d_dat_o != 32'd0) begin io_ack <= 1'b0; idle_on <= 1'b1; idle_left <= d_dat_o; end
					8'h50: begin io_ack <= 1'b0; fw_on <= 1'b1; end
					8'h54: vbase <= d_dat_o[20:0];
					8'h58: begin cur_on <= d_dat_o[31]; cur_y <= d_dat_o[26:16]; cur_x <= d_dat_o[10:0]; end
					8'h30: begin wpage <= d_dat_o[31]; page_thr <= d_dat_o[21:2]; end
					8'h34: begin vpage <= d_dat_o[31]; vpage_row <= d_dat_o[8:0]; end
					8'h60: begin spi_wr_dat <= 1'b1; spi_wd <= d_dat_o[15:0]; end
					8'h64: begin spi_wr_cs <= 1'b1; spi_wd <= d_dat_o[15:0]; spi_cs_r <= d_dat_o[3:0]; end
					8'h68: begin spi_wr_div <= 1'b1; spi_wd <= d_dat_o[15:0]; spi_div_r <= d_dat_o[15:0]; end
					default: ;
				endcase
			end
			// the voice engine window and the rest: acked, nothing
		end else begin
			io_ack <= 1'b1;
			io_dat <= v_win ? v_q : 32'd0;
			if (io_regs) case (io_off[7:0])
				8'h0c: io_dat <= cycles;
				8'h10: io_dat <= { 27'd0, midi_usb_full, mout_full, ~min_empty, ~cin_empty, con_out_full };
				8'h38: if (min_empty) io_dat <= 32'hffffffff;
				       else begin io_dat <= { 24'd0, min_mem[min_r] }; min_r <= min_r + 6'd1; end
				8'h14: if (cin_empty) io_dat <= 32'hffffffff;
				       else begin io_dat <= { 24'd0, cin_mem[cin_r] }; cin_r <= cin_r + 8'd1; end
				8'h18: io_dat <= kbd[31:0];
				8'h1c: io_dat <= { kbd_n, kbd[55:32] };
				8'h20: begin
					io_dat <= { ms_btn, ms_dy, ms_dx };
					wheel <= ms_dz;
					if (ms_wr) begin
						ms_dx <= sat_add(12'sd0, ms_x);
						ms_dy <= sat_add(12'sd0, ms_y);
						ms_dz <= sat_add(12'sd0, ms_z);
					end else begin
						ms_dx <= 12'sd0; ms_dy <= 12'sd0; ms_dz <= 12'sd0;
					end
				end
				8'h24: io_dat <= { {20{wheel[11]}}, wheel };
				8'h28: io_dat <= sw;
				8'h2c: io_dat <= frames;
				8'h40: begin io_dat <= us[31:0]; us_hi <= us[63:32]; end
				8'h44: io_dat <= us_hi;
				8'h60: io_dat <= { 23'd0, spi_busy, spi_rdat };
				8'h64: io_dat <= { 28'd0, spi_cs_r };
				8'h68: io_dat <= { 16'd0, spi_div_r };
				default: ;
			endcase
		end
	end

	// loader
	if (ld_wr && !ld_pend && ld_kind == 2'd0) begin
		ld_pend <= 1'b1;
		ld_d <= ld_data;
		ld_a <= ld_addr[24:0];
	end
	if (own == O_LD && sd_ack) ld_pend <= 1'b0;
end

// ------------------------------------------------------------------ CPU bus answers

always @(*) begin
	i_ack = (own == O_I) & sd_ack;
	i_dat_i = sd_dat;
	d_ack = ((own == O_D) & sd_ack) | sr_ack | io_ack;
	d_dat_i = d_io ? io_dat : d_sd ? sd_dat : sr_dat;
end

endmodule
