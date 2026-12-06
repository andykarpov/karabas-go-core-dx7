`timescale 1ns / 1ps
`default_nettype wire

/*
 DX7 x8 core for Karabas Go (VGA, PCM5102). Made by tools/mktops.py from karabas_minig_top.v
 (do not edit: change that one and run it): the same except the pins, the MCU link (MCU_SCK not on a
 clock pin) and the video: 24 bit RGB to the VGA DAC with its pixel clock on V_CLK (inverted clk_pix), the
 FT812 off that bus (FT_OE_N = 1), no HDMI. No ADC. The floppy connector is not used (its outputs 0), the
 SAM2695 is held in reset.
 dx7_soc (VexRiscv + the DX7 engine,
 docs/PLAN.md) with the board glue of karabas-go-modules. After the top of core-maximite (core-doom).

 Clocks: one PLL, VCO 750 MHz (50 * 15): clk_sys 75 MHz (the SoC, the MCU link), clk_sdr 75 MHz at 225
 degrees (SDR_CLK through an ODDR2, as core-archie), clk_pix 25 MHz (640 x 480 at 60 Hz, the OSD, HDMI, the
 audio), clk_hdmi / clk_hdmi_n 125 MHz (the serialiser), clk_8 8.33 MHz (FT_CLK_OUT).

 Memory: the program (the ROM of the .kg) in the SDRAM, the frame (640 x 480, a byte a pixel) in the SRAM.
 Video: dx7_video (the whole 640 x 480, syncs and de always, palette, hardware cursor), the OSD of
 link v2 over it, HDMI. Syncs negative.
 Console: port 0 of kg_mcu2 (the USB serial) <-> dx7_soc (the output of the firmware); the keyboard: the USB
 boot report of kg_mcu2 (KBD); the mouse: MS_* (with the wheel).
 The base set of the board: the ADC (PCM1808: the line in and the SAM2695) clocked and read but not mixed (a hum,
 user 2026-12-02); the DX7 engine -> PCM5102 and HDMI (48 kHz),
 the peaks of the mix to the mcu (AUX), MIDI_TX = the DIN MIDI out of the firmware (MMIO MIDI_OUT), FT_CLK_OUT 8.33 MHz.
 A synth has no tape: TAPE_OUT 0, no tape monitor.

 Soft switches (the index of the item in the osd of core.json): 0 Reset, 1 MIDI thru (MIDI_TX + the ADC in the mix).
*/

module karabas_go_top (
	input wire CLK_50MHZ,

	inout wire UART_RX,
	inout wire UART_TX,
	inout wire UART_CTS,
	inout wire ESP_RESET_N,
	inout wire ESP_BOOT_N,

	output wire [20:0] MA,
	inout wire [15:0] MD,
	output wire [1:0] MWR_N,
	output wire [1:0] MRD_N,

	output wire [1:0] SDR_BA,
	output wire [12:0] SDR_A,
	output wire SDR_CLK,
	output wire [1:0] SDR_DQM,
	output wire SDR_WE_N,
	output wire SDR_CAS_N,
	output wire SDR_RAS_N,
	inout wire [15:0] SDR_DQ,

	output wire SD_CS_N,
	output wire SD_CLK,
	output wire SD_DI,
	input wire SD_DO,
	input wire SD_DET_N,

	output wire [7:0] VGA_R,
	output wire [7:0] VGA_G,
	output wire [7:0] VGA_B,
	output wire VGA_HS,
	output wire VGA_VS,
	output wire V_CLK,

	output wire FT_SPI_CS_N,
	output wire FT_SPI_SCK,
	input wire FT_SPI_MISO,
	output wire FT_SPI_MOSI,
	input wire FT_INT_N,
	input wire FT_CLK,
	output wire FT_OE_N,

	output wire [2:0] WA,
	output wire [1:0] WCS_N,
	output wire WRD_N,
	output wire WWR_N,
	output wire WRESET_N,
	inout wire [15:0] WD,

	input wire FDC_INDEX,
	output wire [1:0] FDC_DRIVE,
	output wire FDC_MOTOR,
	output wire FDC_DIR,
	output wire FDC_STEP,
	output wire FDC_WDATA,
	output wire FDC_WGATE,
	input wire FDC_TR00,
	input wire FDC_WPRT,
	input wire FDC_RDATA,
	output wire FDC_SIDE_N,

	output wire TAPE_OUT,
	input wire TAPE_IN,
	output wire BEEPER,

	output wire DAC_LRCK,
	output wire DAC_DAT,
	output wire DAC_BCK,
	output wire DAC_MUTE,

	input wire MCU_CS_N,
	input wire MCU_SCK,
	inout wire MCU_MOSI,
	output wire MCU_MISO,
	input wire MCU_SPI_FT_CS_N,
	input wire MCU_SPI_SD2_CS_N,
	inout wire [1:0] MCU_SPI_IO, // [0] INT of link v2 (firmware IO1, GPIO2), [1] unused (IO0, GPIO14)

	output wire MIDI_TX,
	output wire MIDI_CLK,
	output wire MIDI_RESET_N,

	output wire FLASH_CS_N,
	input wire FLASH_DO,
	output wire FLASH_DI,
	output wire FLASH_SCK,
	output wire FLASH_WP_N,
	output wire FLASH_HOLD_N
);

// ------------------------------------------------------------------ unused

assign WA = 3'b000;
assign WCS_N = 2'b11;
assign WRD_N = 1'b1;
assign WWR_N = 1'b1;
assign WRESET_N = 1'b1;
assign WD = 16'bz;

assign ESP_RESET_N = 1'bz;
assign ESP_BOOT_N = 1'bz;
assign UART_RX = 1'bz;
assign UART_TX = 1'bz;
assign UART_CTS = 1'bz;

assign TAPE_OUT = 1'b0;
assign FT_OE_N = 1'b1;     // the FT812 does not drive the video DAC
assign BEEPER = 1'b0;
assign DAC_MUTE = 1'b1;    // soft mute of the PCM5102: 1 = sound on

// the floppy connector is not used: its outputs 0 (the board inverts them: high = active)
assign FDC_DRIVE = 2'b00;
assign FDC_MOTOR = 1'b0;
assign FDC_DIR = 1'b0;
assign FDC_STEP = 1'b0;
assign FDC_WDATA = 1'b0;
assign FDC_WGATE = 1'b0;
assign FDC_SIDE_N = 1'b0;
// MIDI thru (OSD item 1): MIDI_TX plays the SAM2695 and its sound (through the ADC) is mixed; off: both silent
wire midi_thru;
assign MIDI_TX = midi_thru ? midi_tx : 1'b1;
// the SAM2695 synth: out of reset with MIDI thru, its clock 75 MHz x 29 / 177 = 12.288 MHz
assign MIDI_RESET_N = midi_thru;

// the flash chip (the SDRAM /CS is hard wired on Go): not selected
assign FLASH_CS_N = 1'b1;
assign FLASH_DI = 1'b1;
assign FLASH_SCK = 1'b0;
assign FLASH_WP_N = 1'b1;
assign FLASH_HOLD_N = 1'b1;

// ------------------------------------------------------------------ clocks

wire [5:0] pll_clk;
wire pll_locked;
kg_pll #(
	.CLKIN_PERIOD(20.0),
	.CLKFBOUT_MULT(15),      // VCO 750 MHz
	.CLKOUT0_DIVIDE(10),     // clk_sys 75 MHz
	.CLKOUT1_DIVIDE(10),     // clk_sdr 75 MHz, 225 degrees
	.CLKOUT1_PHASE(225.0),
	.CLKOUT2_DIVIDE(30),     // clk_pix 25 MHz
	.CLKOUT3_DIVIDE(6),      // clk_hdmi 125 MHz
	.CLKOUT4_DIVIDE(6),      // clk_hdmi_n 125 MHz, 180 degrees
	.CLKOUT4_PHASE(180.0),
	.CLKOUT5_DIVIDE(90)      // clk_8 8.33 MHz
) pll (
	.clk_in(CLK_50MHZ),
	.rst(1'b0),
	.clk_out(pll_clk),
	.locked(pll_locked)
);
wire clk_sys = pll_clk[0];
wire clk_sdr = pll_clk[1];
wire clk_pix = pll_clk[2];
wire clk_hdmi = pll_clk[3];
wire clk_hdmi_n = pll_clk[4];
wire clk_8 = pll_clk[5];
// the SAM2695 clock (MIDI thru above)
wire midi_clk_fx, midi_clk;
DCM_CLKGEN #(.CLKIN_PERIOD(13.333), .CLKFX_MULTIPLY(29), .CLKFX_DIVIDE(177), .CLKFXDV_DIVIDE(2))
	dcm_midi (.CLKIN(clk_sys), .RST(1'b0), .FREEZEDCM(1'b0), .PROGCLK(1'b0), .PROGDATA(1'b0), .PROGEN(1'b0),
	.CLKFX(midi_clk_fx), .CLKFX180(), .CLKFXDV(), .LOCKED(), .PROGDONE(), .STATUS());
BUFG bufg_midi_clk (.I(midi_clk_fx), .O(midi_clk));
ODDR2 oddr_midi_clk (.Q(MIDI_CLK), .C0(midi_clk), .C1(~midi_clk), .CE(1'b1), .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0));

(* KEEP = "TRUE" *) wire areset_async = ~pll_locked;
wire areset, areset_pix;
kg_sync #(.W(1), .STAGES(2), .INIT(1'b1)) sync_areset (.clk(clk_sys), .d(areset_async), .q(areset));
kg_sync #(.W(1), .STAGES(2), .INIT(1'b1)) sync_areset_pix (.clk(clk_pix), .d(areset_async), .q(areset_pix));

// the pixel clock of the VGA DAC, inverted: the DAC latches on the rising V_CLK, mid-pixel of the
// VGA_* IOB flip-flops on the rising clk_pix (no FT_CLK_OUT on Go: the FT812 has its crystal)
ODDR2 oddr_v_clk (.Q(V_CLK), .C0(clk_pix), .C1(~clk_pix), .CE(1'b1), .D0(1'b0), .D1(1'b1), .R(1'b0), .S(1'b0));
ODDR2 oddr_sdr_clk (.Q(SDR_CLK), .C0(clk_sdr), .C1(~clk_sdr), .CE(1'b1), .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0));

// ------------------------------------------------------------------ MCU

// MCU_SCK is not on a clock pin before rev.G (CLOCK_DEDICATED_ROUTE = FALSE in the ucf)
wire mcu_sck = MCU_SCK, mcu_sck_ibufg = MCU_SCK;

wire mcu_int;
assign MCU_SPI_IO[0] = mcu_int;   // INT of link v2 on N9 (IO1 of the firmware)
assign MCU_SPI_IO[1] = 1'bz;

wire [55:0] kbd;
wire kbd_wr;
wire [7:0] ms_x, ms_y, ms_z, ms_b;
wire ms_wr;
wire [1:0] ld_kind;
wire [7:0] ld_data;
wire [31:0] ld_addr;
wire ld_active, ld_wr, ld_ready;
wire [8*2-1:0] sw;
wire dvi_only;
wire ft_cs_n, ft_mosi, ft_spi_on, spi_sck, spi_mosi, spi_cs_n;
wire [15:0] dbg_addr;
reg [15:0] dbg_data = 16'd0;
wire osd_wr, osd_en, osd_zoom;
wire [11:0] osd_waddr;
wire [7:0] osd_wdata;
wire [23:0] osd_fg, osd_bg;
wire [1:0] osd_alpha, osd_place;
wire [4:0] osd_px, osd_ph;
wire [3:0] osd_py;
wire [5:0] osd_pw;
wire [31:0] port_out_data;
wire [3:0] port_out_wr, port_in_full;
wire con_in_ready, con_out_wr, midi_in_ready, midi_tx, midi_usb_wr;
wire [7:0] midi_usb_data;
wire [7:0] con_out_data;
wire [23:0] matrix_cmd;
wire matrix_cmd_wr;

kg_mcu2 #(
	.SW_N(2),
	.CS_FILTER(3),
	.CAPS(16'h0210),     // bit 4: the core drives LD_READY, bit 9: MIDI IN (the USB MIDI keyboard on PORT 2)
	.ENABLE_OSD(1),
	.ENABLE_IMG(0),
	.ENABLE_RTC(0),
	.ENABLE_PORTS(4'b0101), // port 0: the USB serial = the console, port 2: USB MIDI in / out
	.PORT_IN_AW(8),      // 256 bytes to the host (a LIST goes out at the CPU's pace)
	.ENABLE_AUX(1),      // MATRIX_CMD: the audio peaks; DEBUG_*: the state of the core
	.ENABLE_FT(1),
	.ENABLE_SD2(0)       // the SD2 slot belongs to the core (spi_master in dx7_soc: Disk Op on FatFs)
) mcu (
	.CLK(clk_sys),
	.N_RESET(~areset),

	.MCU_SCK(mcu_sck),
	.MCU_MOSI(MCU_MOSI),
	.MCU_MISO(MCU_MISO),
	.MCU_SS(MCU_CS_N),
	.MCU_INT(mcu_int),
	.MCU_SPI_FT_SS(MCU_SPI_FT_CS_N),
	.MCU_SPI_SD2_SS(MCU_SPI_SD2_CS_N),

	.SW(sw), .SW_WR(), .SW_INDEX(), .SW_VALUE(), .HW_ID(), .DVI_ONLY(dvi_only), .CORE_BUILD(), .FW_BUILD(),
	.BUSY(), .BTNS(), .RELOAD_REQ(1'b0), .RELOAD_CORE(8'd0),

	.KBD(kbd), .KBD_WR(kbd_wr),
	.PS2_CODE(), .PS2_KIND(), .PS2_WR(),
	.MS_X(ms_x), .MS_Y(ms_y), .MS_Z(ms_z), .MS_B(ms_b), .MS_WR(ms_wr),
	.JOY_L(), .JOY_R(), .JOY_WR(),
	.PS2_CMD(16'h0000), .PS2_CMD_WR(1'b0),

	.LD_KIND(ld_kind), .LD_SLOT(), .LD_SIZE(), .LD_EXT(), .LD_START(), .LD_ACTIVE(ld_active), .LD_END(),
	.LD_ADDR(ld_addr), .LD_DATA(ld_data), .LD_WR(ld_wr), .LD_READY(ld_ready),

	.OSD_WR(osd_wr), .OSD_WADDR(osd_waddr), .OSD_WDATA(osd_wdata), .OSD_EN(osd_en),
	.OSD_FG(osd_fg), .OSD_BG(osd_bg), .OSD_ALPHA(osd_alpha), .OSD_PX(osd_px), .OSD_PY(osd_py),
	.OSD_PW(osd_pw), .OSD_PH(osd_ph), .OSD_PLACE(osd_place), .OSD_ZOOM(osd_zoom),

	.SDC_IMG_MOUNTED(), .SDC_IMG_SIZE(), .SDC_RD(8'd0), .SDC_WR(8'd0),
	.SDC_SECTOR(32'd0), .SDC_BUSY(), .SDC_DONE(), .SDC_ERROR(), .SDC_SLOT(),
	.SDC_BYTE_IN_STROBE(), .SDC_BYTE_ADDR(), .SDC_BYTE_IN_DATA(),
	.SDC_BYTE_OUT_DATA(8'd0), .IMG_WP(), .IMG_PHYS_WR(), .IMG_PHYS(), .IMG_FLUSH(),
	.FDD_CHNG_WR(), .FDD_CHNG(),
	.BK_MOUNT(), .BK_FLUSHED(1'b0), .BK_SLOT(3'd0), .BK_SIZE(), .BK_KIND(8'd0), .BK_RESULT(8'd0),
	.FDD_CHNG_REQ(1'b0), .FDD_CHNG_DS(2'd0), .IMG_ACTIVE(),
	.PORT_OUT_DATA(port_out_data), .PORT_OUT_WR(port_out_wr), .PORT_OUT_READY({ 1'b1, midi_in_ready, 1'b1, con_in_ready }),
	.PORT_IN_DATA({ 8'd0, midi_usb_data, 8'd0, con_out_data }), .PORT_IN_WR({ 1'b0, midi_usb_wr, 1'b0, con_out_wr }),
	.PORT_CFG(128'd0), .PORT_IN_FULL(port_in_full), .PORT_STAT(), .PORT_STAT_WR(),
	.RTC_A(8'd0), .RTC_DI(8'd0), .RTC_CS(1'b0), .RTC_WR_N(1'b1), .MATRIX_CMD(matrix_cmd), .MATRIX_CMD_WR(matrix_cmd_wr),
	.DEBUG_ADDR(dbg_addr), .DEBUG_DATA(dbg_data), .RTC_DO(),

	.FT_SPI_ON(ft_spi_on), .FT_VGA_ON(), .FT_RESET(), .FT_SCK(), .FT_MOSI(ft_mosi), .FT_MISO(FT_SPI_MISO),
	.FT_CS_N(ft_cs_n),
	.SD2_SCK(), .SD2_MOSI(), .SD2_MISO(1'b1), .SD2_CS_N()
);

assign FT_SPI_CS_N = ft_spi_on ? ft_cs_n : 1'b1;
assign FT_SPI_SCK = ft_spi_on ? mcu_sck_ibufg : 1'b1;
assign FT_SPI_MOSI = ft_spi_on ? ft_mosi : 1'b1;
assign SD_CS_N = spi_cs_n;
assign SD_DI = spi_mosi;
assign SD_CLK = spi_sck;

wire sw_reset = sw[0*8];
assign midi_thru = sw[1*8];

// ------------------------------------------------------------------ the SoC

wire [15:0] sdr_dq_o, sdr_dq_oe_n, md_o, md_oe_n;
genvar gi;
generate
	for (gi = 0; gi < 16; gi = gi + 1) begin : g_io
		assign SDR_DQ[gi] = sdr_dq_oe_n[gi] ? 1'bz : sdr_dq_o[gi];
		assign MD[gi] = md_oe_n[gi] ? 1'bz : md_o[gi];
	end
endgenerate

wire vid_req, vid_we, vid_busy, cpu_run;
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
wire [8:0] dbg_exit;

// the sound of the core: the voice engine (dx7_soc: dx7_engine), a sample per toggle of aud_t (the HDMI 48 kHz,
// below)
wire signed [15:0] pcm_l, pcm_r;
wire pcm_t;
reg aud_t = 1'b0;

dx7_soc soc (
	.clk(clk_sys),
	.reset(areset | sw_reset),
	.ld_kind(ld_kind), .ld_active(ld_active), .ld_addr(ld_addr), .ld_data(ld_data), .ld_wr(ld_wr), .ld_ready(ld_ready),
	.kbd(kbd), .kbd_wr(kbd_wr), .ms_x(ms_x), .ms_y(ms_y), .ms_z(ms_z), .ms_b(ms_b), .ms_wr(ms_wr), .sw({ 16'd0, sw }),
	.con_in_data(port_out_data[7:0]), .con_in_wr(port_out_wr[0]), .con_in_ready(con_in_ready),
	.midi_in_data(port_out_data[23:16]), .midi_in_wr(port_out_wr[2]), .midi_in_ready(midi_in_ready),
	.con_out_data(con_out_data), .con_out_wr(con_out_wr), .con_out_full(port_in_full[0]),
	.midi_tx(midi_tx), .midi_usb_data(midi_usb_data), .midi_usb_wr(midi_usb_wr), .midi_usb_full(port_in_full[2]),
	.vid_req(vid_req), .vid_adr(vid_adr), .vid_len(vid_len), .vid_we(vid_we), .vid_wa(vid_wa), .vid_wd(vid_wd),
	.vid_busy(vid_busy), .vbase(vbase), .pal_we(pal_we), .pal_a(pal_a), .pal_d(pal_d),
	.cur_we(cur_we), .cur_a(cur_a), .cur_d(cur_d), .cur_x(cur_x), .cur_y(cur_y), .cur_on(cur_on), .vpage(vpage), .vpage_row(vpage_row), .frame_t(frame_t),
	.aud_t(aud_t), .pcm_l(pcm_l), .pcm_r(pcm_r), .pcm_t(pcm_t),
	.spi_sck(spi_sck), .spi_mosi(spi_mosi), .spi_miso(SD_DO), .spi_cs_n(spi_cs_n),
	.dbg_exit(dbg_exit), .cpu_run(cpu_run),
	.sdr_a(SDR_A), .sdr_ba(SDR_BA), .sdr_dq_i(SDR_DQ), .sdr_dq_o(sdr_dq_o), .sdr_dq_oe_n(sdr_dq_oe_n),
	.sdr_dqm(SDR_DQM), .sdr_ras_n(SDR_RAS_N), .sdr_cas_n(SDR_CAS_N), .sdr_we_n(SDR_WE_N),
	.MA(MA), .MD_I(MD), .MD_O(md_o), .MD_OE_N(md_oe_n), .MWR_N(MWR_N), .MRD_N(MRD_N)
);

// ------------------------------------------------------------------ video

wire [23:0] vid_rgb;
wire vid_hs, vid_vs, vid_de;
dx7_video video (
	.clk_sys(clk_sys),
	.vid_req(vid_req), .vid_adr(vid_adr), .vid_len(vid_len), .vid_we(vid_we), .vid_wa(vid_wa), .vid_wd(vid_wd),
	.vid_busy(vid_busy), .vbase(vbase), .show(cpu_run),
	.pal_we(pal_we), .pal_a(pal_a), .pal_d(pal_d), .cur_we(cur_we), .cur_a(cur_a), .cur_d(cur_d),
	.cur_x(cur_x), .cur_y(cur_y), .cur_on(cur_on), .vpage(vpage), .vpage_row(vpage_row), .frame_t(frame_t),
	.clk_pix(clk_pix), .rgb(vid_rgb), .hs(vid_hs), .vs(vid_vs), .de(vid_de)
);

wire [23:0] osd_rgb;
wire osd_hs, osd_vs, osd_de;
kg_l2_osd_overlay osd (
	.wclk(clk_sys),
	.osd_wr(osd_wr), .osd_waddr(osd_waddr), .osd_wdata(osd_wdata), .osd_en(osd_en),
	.osd_fg(osd_fg), .osd_bg(osd_bg), .osd_alpha(osd_alpha), .osd_px(osd_px), .osd_py(osd_py),
	.osd_pw(osd_pw), .osd_ph(osd_ph), .osd_place(osd_place), .osd_zoom(osd_zoom),
	.icon_on(8'd0), .icon_act(8'd0),
	.clk(clk_pix),
	.rgb_i(vid_rgb), .hs_i(vid_hs), .vs_i(vid_vs), .de_i(vid_de),
	.rgb_o(osd_rgb), .hs_o(osd_hs), .vs_o(osd_vs), .de_o(osd_de)
);

// ------------------------------------------------------------------ audio

wire signed [15:0] snd_l, snd_r;
dx7_audio audio (
	.clk_a(clk_pix),
	.reset(areset_pix),
	.adc_bck(),
	.adc_lrck(),
	.adc_dout(1'b0),
	.adc_gain(midi_thru ? 3'd4 : 3'd0),   // x2 with MIDI thru (the SAM2695 is quiet), else not mixed (a hum, 2026-12-02)
	.pcm_l(pcm_l), .pcm_r(pcm_r), .pcm_t(pcm_t),
	.snd_l(snd_l),
	.snd_r(snd_r)
);
// the peaks of the mix to the mcu (the LED matrix / FT level meters), in clk_sys of kg_mcu2: snd_* are
// registers of clk_pix of the same PLL (25 / 75 MHz, related: the paths are timed)
audio_peaks #(.PERIOD_BITS(20)) peaks (.clk(clk_sys), .audio_l(snd_l), .audio_r(snd_r), .cmd_wr(matrix_cmd_wr), .cmd(matrix_cmd));

// 48 kHz, the sample clock of the voice engine (aud_t): + 6 per clock of 25 MHz, modulo 3125 (exact)
reg [11:0] aud_acc = 12'd0;
reg aud_stb = 1'b0;
always @(posedge clk_pix) begin
	aud_stb <= 1'b0;
	if (aud_acc >= 12'd3119) begin
		aud_acc <= aud_acc + 12'd6 - 12'd3125;
		aud_stb <= 1'b1;
		aud_t <= ~aud_t;
	end else
		aud_acc <= aud_acc + 12'd6;
end

// ------------------------------------------------------------------ the PCM5102
// At exactly 48 kHz as the engine and HDMI (the same crystal): 12.288 MHz = 256 fs = 75 MHz x 512 / 3125, by two
// DCM_CLKGEN (D <= 256): 75 x 32 / 25 = 96 MHz, 96 x 16 / 125 = 12.288 MHz. History (board, 2026-12-05): from
// clk_pix the DAC ran at 48.83 kHz (25 MHz / 512): a sample repeated ~828 times a second, sidebands on every note;
// one DCM (75 x 29 / 177 = 48000.6 Hz) left a click every ~1.8 s (a repeated sample, heard even on a sine).
// The pair goes over by a toggle: taken at aud_stb, held a whole sample, the DAC clock takes it after the
// synchronised toggle (the clocks are locked in frequency, not in phase).
wire clk_dac96_fx, clk_dac96, clk_dac_fx, clk_dac;
DCM_CLKGEN #(.CLKIN_PERIOD(13.333), .CLKFX_MULTIPLY(32), .CLKFX_DIVIDE(25), .CLKFXDV_DIVIDE(2))
	dcm_dac96 (.CLKIN(clk_sys), .RST(1'b0), .FREEZEDCM(1'b0), .PROGCLK(1'b0), .PROGDATA(1'b0), .PROGEN(1'b0),
	.CLKFX(clk_dac96_fx), .CLKFX180(), .CLKFXDV(), .LOCKED(), .PROGDONE(), .STATUS());
BUFG bufg_dac96 (.I(clk_dac96_fx), .O(clk_dac96));
DCM_CLKGEN #(.CLKIN_PERIOD(10.417), .CLKFX_MULTIPLY(16), .CLKFX_DIVIDE(125), .CLKFXDV_DIVIDE(2))
	dcm_dac (.CLKIN(clk_dac96), .RST(1'b0), .FREEZEDCM(1'b0), .PROGCLK(1'b0), .PROGDATA(1'b0), .PROGEN(1'b0),
	.CLKFX(clk_dac_fx), .CLKFX180(), .CLKFXDV(), .LOCKED(), .PROGDONE(), .STATUS());
BUFG bufg_dac (.I(clk_dac_fx), .O(clk_dac));
wire areset_dac;
kg_sync #(.W(1), .STAGES(2), .INIT(1'b1)) sync_areset_dac (.clk(clk_dac), .d(areset_async), .q(areset_dac));
reg [15:0] dac_hl = 16'd0, dac_hr = 16'd0;
reg dac_ht = 1'b0;
always @(posedge clk_pix)
	if (aud_stb) begin dac_hl <= snd_l; dac_hr <= snd_r; dac_ht <= ~dac_ht; end
wire dac_ts;
kg_sync #(.W(1)) sync_dac_t (.clk(clk_dac), .d(dac_ht), .q(dac_ts));
reg dac_tp = 1'b0;
reg [15:0] dac_l = 16'd0, dac_r = 16'd0;
always @(posedge clk_dac) begin
	dac_tp <= dac_ts;
	if (dac_ts != dac_tp) begin dac_l <= dac_hl; dac_r <= dac_hr; end
end
kg_pcm5102 #(.DIV_BITS(1)) dac (  // 12.288 MHz / 256 = 48 kHz, bck 32 fs
	.clk(clk_dac),
	.reset(areset_dac),
	.left(dac_l),
	.right(dac_r),
	.din(DAC_DAT),
	.bck(DAC_BCK),
	.lrck(DAC_LRCK)
);

// ------------------------------------------------------------------ VGA

// 640 x 480 at 60 Hz: negative syncs as on HDMI, black outside de (the DAC has no blank input); the
// OSD output is registered with them
reg vga_hs = 1'b1, vga_vs = 1'b1;
reg [23:0] vga_rgb = 24'd0;
always @(posedge clk_pix) begin
	vga_hs <= ~osd_hs;
	vga_vs <= ~osd_vs;
	vga_rgb <= osd_de ? osd_rgb : 24'd0;
end
assign VGA_R = vga_rgb[23:16];
assign VGA_G = vga_rgb[15:8];
assign VGA_B = vga_rgb[7:0];
assign VGA_HS = vga_hs;
assign VGA_VS = vga_vs;

// ------------------------------------------------------------------ debug

// DEBUG_ADDR: { cpu_run, exit seen, 6'd0, the last console byte out }; DEBUG_DATA: the exit code
reg [7:0] last_out = 8'd0;
assign dbg_addr = { cpu_run, dbg_exit[8], 6'd0, last_out };
always @(posedge clk_sys) begin
	if (con_out_wr) last_out <= con_out_data;
	dbg_data <= { 7'd0, dbg_exit };
end

endmodule
