`timescale 1ns / 1ps
`default_nettype none
// Ф1 Verilator top of tb_rtl.cpp: dx7_soc + dx7_video as the board tops connect them (no kg_mcu2, no HDMI);
// the testbench drives both clocks (clk_pix = clk_sys / 3), the pins of the memories, the keyboard report and
// the mouse. After mm_tb.v of core-maximite.
module dx7_tb (
	input wire clk_sys,
	input wire clk_pix,
	input wire reset,
	input wire [55:0] kbd,
	input wire kbd_wr,
	input wire [7:0] ms_x,
	input wire [7:0] ms_y,
	input wire [7:0] ms_z,
	input wire [7:0] ms_b,
	input wire ms_wr,
	input wire [7:0] midi_in_data,          // Ф4: the bytes of the USB MIDI keyboard (kg_mcu2 PORT 2)
	input wire midi_in_wr,
	output wire midi_in_ready,
	output wire [7:0] con_out_data,
	output wire con_out_wr,
	input wire [31:0] sw,                    // the OSD switches (kg_mcu2 SW)
	output wire midi_tx,                     // the DIN MIDI out (31250 baud)
	output wire [7:0] midi_usb_data,         // MIDI out to the mcu (kg_mcu2 PORT 2: USB MIDI)
	output wire midi_usb_wr,
	output wire [8:0] dbg_exit,
	output wire cpu_run,
	output wire signed [15:0] pcm_l,       // the engine (dx7_engine), a sample per toggle of pcm_t
	output wire signed [15:0] pcm_r,
	output wire pcm_t,
	// the reverb's ports (hierarchical: tb_rtl checks it against its C model)
	output wire rv_smp, output wire signed [15:0] rv_send, output wire rv_en, output wire [14:0] rv_fb,
	output wire [14:0] rv_damp1, output wire [15:0] rv_wet, output wire rv_stb, output wire signed [15:0] rv_l,
	output wire signed [15:0] rv_r, output wire [15:0] rv_over,
	output wire [12:0] sdr_a,
	output wire [1:0] sdr_ba,
	input wire [15:0] sdr_dq_i,
	output wire [15:0] sdr_dq_o,
	output wire [15:0] sdr_dq_oe_n,
	output wire [1:0] sdr_dqm,
	output wire sdr_ras_n,
	output wire sdr_cas_n,
	output wire sdr_we_n,
	output wire [20:0] MA,
	input wire [15:0] MD_I,
	output wire [15:0] MD_O,
	output wire [15:0] MD_OE_N,
	output wire [1:0] MWR_N,
	output wire [1:0] MRD_N,
	output wire [23:0] rgb,
	output wire hs,
	output wire vs,
	output wire de,
	// the SD2 card (tb_rtl.cpp: sdcard.h at the pins)
	output wire spi_sck,
	output wire spi_mosi,
	input wire spi_miso,
	output wire spi_cs_n,
	// debug: the MMIO accesses of the CPU and the instruction bus
	output wire dbg_io,
	output wire dbg_we,
	output wire [31:0] dbg_adr,
	output wire [31:0] dbg_dat,
	output wire [31:0] dbg_iadr,
	output wire dbg_ireq
);
assign dbg_io = soc.io_go;
assign dbg_we = soc.d_we;
assign dbg_adr = { soc.d_adr, 2'b00 };
assign dbg_dat = soc.d_dat_o;
assign dbg_iadr = { soc.i_adr, 2'b00 };   // the line fill address (I$ misses), not the PC
assign dbg_ireq = soc.i_req;
wire vid_req, vid_we, vid_busy;
wire [20:0] vid_adr, vbase;
wire [8:0] vid_len, vid_wa;
wire [15:0] vid_wd;
wire pal_we, cur_we, cur_on, frame_t, vpage;
wire [8:0] vpage_row;
wire [7:0] pal_a;
wire [23:0] pal_d;
wire [5:0] cur_a;
wire [31:0] cur_d;
wire signed [10:0] cur_x, cur_y;
// the 48 kHz toggle as the board top (clk_pix 25 MHz: + 6 modulo 3125)
reg [11:0] aud_acc = 12'd0;
reg aud_t = 1'b0;
always @(posedge clk_pix)
	if (aud_acc >= 12'd3119) begin aud_acc <= aud_acc + 12'd6 - 12'd3125; aud_t <= ~aud_t; end
	else aud_acc <= aud_acc + 12'd6;
dx7_soc #(.SDRAM_INIT_CLOCKS(15'd100)) soc (
	.clk(clk_sys), .reset(reset),
	.ld_kind(2'd0), .ld_active(1'b0), .ld_addr(32'd0), .ld_data(8'd0), .ld_wr(1'b0), .ld_ready(),
	.kbd(kbd), .kbd_wr(kbd_wr), .ms_x(ms_x), .ms_y(ms_y), .ms_z(ms_z), .ms_b(ms_b), .ms_wr(ms_wr), .sw(sw),
	.con_in_data(8'd0), .con_in_wr(1'b0), .con_in_ready(),
	.midi_in_data(midi_in_data), .midi_in_wr(midi_in_wr), .midi_in_ready(midi_in_ready),
	.con_out_data(con_out_data), .con_out_wr(con_out_wr), .con_out_full(1'b0),
	.midi_tx(midi_tx), .midi_usb_data(midi_usb_data), .midi_usb_wr(midi_usb_wr), .midi_usb_full(1'b0),
	.vid_req(vid_req), .vid_adr(vid_adr), .vid_len(vid_len), .vid_we(vid_we), .vid_wa(vid_wa), .vid_wd(vid_wd),
	.vid_busy(vid_busy), .vbase(vbase), .pal_we(pal_we), .pal_a(pal_a), .pal_d(pal_d),
	.cur_we(cur_we), .cur_a(cur_a), .cur_d(cur_d), .cur_x(cur_x), .cur_y(cur_y), .cur_on(cur_on), .vpage(vpage), .vpage_row(vpage_row), .frame_t(frame_t),
	.aud_t(aud_t), .pcm_l(pcm_l), .pcm_r(pcm_r), .pcm_t(pcm_t),
	.spi_sck(spi_sck), .spi_mosi(spi_mosi), .spi_miso(spi_miso), .spi_cs_n(spi_cs_n),
	.dbg_exit(dbg_exit), .cpu_run(cpu_run),
	.sdr_a(sdr_a), .sdr_ba(sdr_ba), .sdr_dq_i(sdr_dq_i), .sdr_dq_o(sdr_dq_o), .sdr_dq_oe_n(sdr_dq_oe_n),
	.sdr_dqm(sdr_dqm), .sdr_ras_n(sdr_ras_n), .sdr_cas_n(sdr_cas_n), .sdr_we_n(sdr_we_n),
	.MA(MA), .MD_I(MD_I), .MD_O(MD_O), .MD_OE_N(MD_OE_N), .MWR_N(MWR_N), .MRD_N(MRD_N)
);
dx7_video video (
	.clk_sys(clk_sys), .vid_req(vid_req), .vid_adr(vid_adr), .vid_len(vid_len), .vid_we(vid_we), .vid_wa(vid_wa),
	.vid_wd(vid_wd), .vid_busy(vid_busy), .vbase(vbase), .show(cpu_run),
	.pal_we(pal_we), .pal_a(pal_a), .pal_d(pal_d), .cur_we(cur_we), .cur_a(cur_a), .cur_d(cur_d),
	.cur_x(cur_x), .cur_y(cur_y), .cur_on(cur_on), .vpage(vpage), .vpage_row(vpage_row), .frame_t(frame_t),
	.clk_pix(clk_pix), .rgb(rgb), .hs(hs), .vs(vs), .de(de)
);
assign rv_smp = soc.engine.reverb.smp_stb;
assign rv_send = soc.engine.reverb.send;
assign rv_en = soc.engine.reverb.en;
assign rv_fb = soc.engine.reverb.fb;
assign rv_damp1 = soc.engine.reverb.damp1;
assign rv_wet = soc.engine.reverb.wet;
assign rv_stb = soc.engine.reverb.wet_stb;
assign rv_l = soc.engine.reverb.wet_l;
assign rv_r = soc.engine.reverb.wet_r;
assign rv_over = soc.engine.reverb.overrun;

endmodule
