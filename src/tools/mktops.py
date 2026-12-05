#!/usr/bin/env python3
"""Makes rtl/karabas_mini_top.v and rtl/karabas_go_top.v from rtl/karabas_minig_top.v, the timing part of
karabas_mini.ucf / karabas_go.ucf from that of karabas_minig.ucf, and karabas_mini.prj / karabas_go.prj from
karabas_minig.prj (karabas: after tools/mktops.py of core-maximite; the pin parts of the Mini / Go ucf, above the
timing mark, are those of core-maximite = core-cpc).

The three tops share everything but the board: change the Mini G top, then run this (every replacement must
match once, else it stops).

Mini (before rev.G): MCU_SCK not on a clock pin (no BUFG), 4 MCU_IO, sigma-delta audio on AUDIO_L / AUDIO_R
  instead of the PCM5102, FT_RESET, the ESP pins; the PCM1808 ADC as Mini G.
Go: VGA 8:8:8 with V_CLK (inverted clk_pix) instead of HDMI (the 48 kHz sample clock of the voice engine stays),
  the FT812 off the video bus (FT_OE_N = 1), the MCU link on MCU_SPI_*, DAC_LRCK / DAC_MUTE, the floppy connector
  unused (its outputs 0), the SDRAM /CS hard wired (FLASH_CS_N = 1: the flash chip), no FT_CLK_OUT, no ADC.
Both: the SAM2695 synth runs with MIDI thru only (MIDI_RESET_N, MIDI_CLK 12.288 MHz from a DCM_CLKGEN): MIDI_TX = the DIN MIDI
  out of the firmware, and on Mini G the firmware owns its reset.
"""
import os
import sys

SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
RTL = os.path.join(SRC, "rtl")


def sub(s, old, new, what):
    if s.count(old) != 1:
        sys.exit("mktops.py: %s: %d matches of %r" % (what, s.count(old), old[:70]))
    return s.replace(old, new)


def cut(s, a_mark, b_mark, new, what):
    if s.count(a_mark) != 1 or s.count(b_mark) != 1:
        sys.exit("mktops.py: %s: marks %r / %r" % (what, a_mark[:40], b_mark[:40]))
    a = s.index(a_mark)
    b = s.index(b_mark, a)
    return s[:a] + new + s[b:]


def ports(s, body):
    a = s.index("module karabas_minig_top (")
    b = s.index("\n);\n", a) + 4
    return s[:a] + body + s[b:]


COMMON_PORTS_HEAD = """	input wire CLK_50MHZ,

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
"""

FLASH_PORTS = """	output wire FLASH_CS_N,
	input wire FLASH_DO,
	output wire FLASH_DI,
	output wire FLASH_SCK,
	output wire FLASH_WP_N,
	output wire FLASH_HOLD_N
);
"""

MINI_PORTS = "module karabas_mini_top (\n" + COMMON_PORTS_HEAD + """
	input wire [7:0] VGA_R,
	input wire [7:0] VGA_G,
	input wire [7:0] VGA_B,
	input wire VGA_HS,
	input wire VGA_VS,

	output wire [3:0] TMDS_P,
	output wire [3:0] TMDS_N,

	output wire FT_SPI_CS_N,
	output wire FT_SPI_SCK,
	input wire FT_SPI_MISO,
	output wire FT_SPI_MOSI,
	input wire FT_INT_N,
	input wire FT_CLK,
	input wire FT_DE,
	input wire FT_AUDIO,
	input wire FT_DISP,
	output wire FT_RESET,
	output wire FT_CLK_OUT,

	output wire [2:0] WA,
	output wire [1:0] WCS_N,
	output wire WRD_N,
	output wire WWR_N,
	output wire WRESET_N,
	inout wire [15:0] WD,

	output wire TAPE_OUT,
	input wire TAPE_IN,

	output wire AUDIO_L,
	output wire AUDIO_R,

	output wire ADC_CLK,
	inout wire ADC_BCK,
	inout wire ADC_LRCK,
	input wire ADC_DOUT,

	input wire MCU_CS_N,
	input wire MCU_SCK,
	inout wire MCU_MOSI,
	output wire MCU_MISO,
	inout wire [3:0] MCU_IO, // [1] INT of link v2, [2] sd2 cs_n, [3] ft cs_n

	output wire MIDI_TX,

	output wire MIDI_CLK,
	output wire MIDI_RESET_N,

""" + FLASH_PORTS

GO_PORTS = "module karabas_go_top (\n" + COMMON_PORTS_HEAD + """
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

""" + FLASH_PORTS

HEADER_G = " DX7 x8 core for Karabas Mini rev.G (HDMI, PCM5102, PCM1808): dx7_soc"

MCU_SCK_G = """wire mcu_sck_ibufg, mcu_sck;
IBUFG ibufg_mcu_sck (.I(MCU_SCK), .O(mcu_sck_ibufg));
BUFG bufg_mcu_sck (.I(mcu_sck_ibufg), .O(mcu_sck));
"""
MCU_SCK_OLD = """// MCU_SCK is not on a clock pin before rev.G (CLOCK_DEDICATED_ROUTE = FALSE in the ucf)
wire mcu_sck = MCU_SCK, mcu_sck_ibufg = MCU_SCK;
"""

PCM_OUT = """	.din(DAC_DAT),
	.bck(DAC_BCK),
	.lrck(DAC_WS)
);
"""


def common(s):
    s = sub(s, "assign ESP32_SPI_CS_N = 1'b1;\n", "assign ESP_RESET_N = 1'bz;\nassign ESP_BOOT_N = 1'bz;\n", "ESP")
    s = sub(s, MCU_SCK_G, MCU_SCK_OLD, "MCU_SCK")
    s = sub(s, "assign MIDI_TX = midi_thru ? midi_tx : 1'b1;\n",
            "assign MIDI_TX = midi_thru ? midi_tx : 1'b1;\n"
            "// the SAM2695 synth: out of reset with MIDI thru, its clock 75 MHz x 29 / 177 = 12.288 MHz\n"
            "assign MIDI_RESET_N = midi_thru;\n"
            "wire midi_clk_fx, midi_clk;\n"
            "DCM_CLKGEN #(.CLKIN_PERIOD(13.333), .CLKFX_MULTIPLY(29), .CLKFX_DIVIDE(177), .CLKFXDV_DIVIDE(2))\n"
            "\tdcm_midi (.CLKIN(clk_sys), .RST(1'b0), .FREEZEDCM(1'b0), .PROGCLK(1'b0), .PROGDATA(1'b0), .PROGEN(1'b0),\n"
            "\t.CLKFX(midi_clk_fx), .CLKFX180(), .CLKFXDV(), .LOCKED(), .PROGDONE(), .STATUS());\n"
            "BUFG bufg_midi_clk (.I(midi_clk_fx), .O(midi_clk));\n"
            "ODDR2 oddr_midi_clk (.Q(MIDI_CLK), .C0(midi_clk), .C1(~midi_clk), .CE(1'b1), .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0));\n",
            "MIDI")
    return s


def mini(s):
    s = sub(s, HEADER_G, " DX7 x8 core for Karabas Mini before rev.G (HDMI, sigma-delta audio, PCM1808). Made by\n"
            " tools/mktops.py from karabas_minig_top.v (do not edit: change that one and run it): the same except the\n"
            " pins, the MCU link (MCU_SCK not on a clock pin), the audio (AUDIO_L / AUDIO_R), the SAM2695 held in reset.\n"
            " dx7_soc", "header")
    s = ports(s, MINI_PORTS)
    s = common(s)
    s = sub(s, "assign TAPE_OUT = 1'b0;\n", "assign TAPE_OUT = 1'b0;\nassign FT_RESET = 1'b1;\n", "FT_RESET")
    s = sub(s, "assign MCU_IO[5:2] = 4'bzzzz;\n", "assign MCU_IO[3:2] = 2'bzz;\n", "MCU_IO")
    a = s.index("// ------------------------------------------------------------------ the PCM5102\n")
    b = s.index(PCM_OUT, a) + len(PCM_OUT)
    s = s[:a] + ("// no I2S DAC on this board: sigma-delta outputs into an RC filter (offset binary)\n"
                 "kg_sigma_delta_dac dac_l (.clk(clk_pix), .reset(areset_pix), .din(snd_l ^ 16'h8000), .dout(AUDIO_L));\n"
                 "kg_sigma_delta_dac dac_r (.clk(clk_pix), .reset(areset_pix), .din(snd_r ^ 16'h8000), .dout(AUDIO_R));\n") + s[b:]
    return s


def go(s):
    s = sub(s, HEADER_G, " DX7 x8 core for Karabas Go (VGA, PCM5102). Made by tools/mktops.py from karabas_minig_top.v\n"
            " (do not edit: change that one and run it): the same except the pins, the MCU link (MCU_SCK not on a\n"
            " clock pin) and the video: 24 bit RGB to the VGA DAC with its pixel clock on V_CLK (inverted clk_pix), the\n"
            " FT812 off that bus (FT_OE_N = 1), no HDMI. No ADC. The floppy connector is not used (its outputs 0), the\n"
            " SAM2695 is held in reset.\n"
            " dx7_soc", "header")
    s = ports(s, GO_PORTS)
    s = common(s)
    s = sub(s, "assign TAPE_OUT = 1'b0;\n",
            "assign TAPE_OUT = 1'b0;\n"
            "assign FT_OE_N = 1'b1;     // the FT812 does not drive the video DAC\n"
            "assign BEEPER = 1'b0;\n"
            "assign DAC_MUTE = 1'b1;    // soft mute of the PCM5102: 1 = sound on\n\n"
            "// the floppy connector is not used: its outputs 0 (the board inverts them: high = active)\n"
            "assign FDC_DRIVE = 2'b00;\nassign FDC_MOTOR = 1'b0;\nassign FDC_DIR = 1'b0;\nassign FDC_STEP = 1'b0;\n"
            "assign FDC_WDATA = 1'b0;\nassign FDC_WGATE = 1'b0;\nassign FDC_SIDE_N = 1'b0;\n", "unused Go")
    s = sub(s, "ODDR2 oddr_ft_clk (.Q(FT_CLK_OUT), .C0(clk_8), .C1(~clk_8), .CE(1'b1), .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0));\n",
            "// the pixel clock of the VGA DAC, inverted: the DAC latches on the rising V_CLK, mid-pixel of the\n"
            "// VGA_* IOB flip-flops on the rising clk_pix (no FT_CLK_OUT on Go: the FT812 has its crystal)\n"
            "ODDR2 oddr_v_clk (.Q(V_CLK), .C0(clk_pix), .C1(~clk_pix), .CE(1'b1), .D0(1'b0), .D1(1'b1), .R(1'b0), .S(1'b0));\n",
            "V_CLK")
    s = sub(s, "assign MCU_IO[1] = mcu_int;\nassign MCU_IO[0] = 1'bz;\nassign MCU_IO[5:2] = 4'bzzzz;\n",
            "assign MCU_SPI_IO[0] = mcu_int;   // INT of link v2 on N9 (IO1 of the firmware)\nassign MCU_SPI_IO[1] = 1'bz;\n", "MCU_IO")
    s = sub(s, "	.MCU_SPI_FT_SS(MCU_IO[3]),\n	.MCU_SPI_SD2_SS(MCU_IO[2]),\n",
            "	.MCU_SPI_FT_SS(MCU_SPI_FT_CS_N),\n	.MCU_SPI_SD2_SS(MCU_SPI_SD2_CS_N),\n", "MCU SS")
    s = sub(s, "	.lrck(DAC_WS)\n", "	.lrck(DAC_LRCK)\n", "DAC_LRCK")
    s = sub(s, "// FLASH_CS_N (T3) is the SDRAM /CS of Mini G2 (rev G: tied low on the board): always selected\n"
               "assign FLASH_CS_N = 1'b0;\n",
            "// the flash chip (the SDRAM /CS is hard wired on Go): not selected\n"
            "assign FLASH_CS_N = 1'b1;\n", "FLASH_CS_N")
    s = sub(s, "	.adc_bck(ADC_BCK),\n	.adc_lrck(ADC_LRCK),\n	.adc_dout(ADC_DOUT),\n",
            "	.adc_bck(),\n	.adc_lrck(),\n	.adc_dout(1'b0),\n", "ADC")
    s = sub(s, "// the PCM1808 master clock: 25 MHz = 256 fs\n"
               "ODDR2 oddr_adc_clk (.Q(ADC_CLK), .C0(clk_pix), .C1(~clk_pix), .CE(1'b1), .D0(1'b1), .D1(1'b0), .R(1'b0), .S(1'b0));\n",
            "", "ADC_CLK")
    # the 48 kHz stays (the sample clock of the voice engine); the HDMI audio samples go
    s = sub(s, "// 48 kHz for hdmi_tx on clk_pix: + 6 per clock of 25 MHz, modulo 3125 (exact)\n",
            "// 48 kHz, the sample clock of the voice engine (aud_t): + 6 per clock of 25 MHz, modulo 3125 (exact)\n", "48k")
    s = sub(s, "reg [23:0] hdmi_l = 24'd0, hdmi_r = 24'd0;\n", "", "hdmi_l decl")
    s = sub(s, "		hdmi_l <= { snd_l, 8'd0 };\n		hdmi_r <= { snd_r, 8'd0 };\n", "", "hdmi_l")
    s = cut(s, "// ------------------------------------------------------------------ HDMI", "// ------------------------------------------------------------------ debug",
            """// ------------------------------------------------------------------ VGA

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

""", "HDMI")
    return s


MARK = "# ------------------------------------------------------------------------------------------------------------\n# Timing constraints"


def ucf(board):
    g = open(os.path.join(SRC, "karabas_minig.ucf")).read()
    if g.count(MARK) != 1:
        sys.exit("mktops.py: no timing mark in karabas_minig.ucf")
    timing = g[g.index(MARK):]
    timing = sub(timing, "karabas_minig_top.v", "karabas_%s_top.v" % board, "ucf top")
    if board == "mini":
        timing = sub(timing, "#   pll_clk<5> 8.33 MHz (/90) -> clk_8: FT_CLK_OUT only (an ODDR2)\n",
                     "#   pll_clk<5> 8.33 MHz (/90) -> clk_8: FT_CLK_OUT only (an ODDR2)\n"
                     "# MCU_SCK is not on a clock pin before rev.G.\n", "ucf mini")
        a = timing.index("# The PCM5102 clock")
        b = timing.index("TS_PIX_TO_DAC", a)
        timing = timing[:a] + timing[timing.index("\n", b) + 1:]   # no PCM5102 on Mini
    if board == "go":
        timing = sub(timing, "#   pll_clk<3> / <4> 125 MHz (/6, 0 / 180 degrees) -> clk_hdmi / clk_hdmi_n: the TMDS serialiser\n",
                     "#   pll_clk<3> / <4>: not used on Go (no HDMI)\n", "ucf go hdmi")
        timing = sub(timing, "#   pll_clk<5> 8.33 MHz (/90) -> clk_8: FT_CLK_OUT only (an ODDR2)\n",
                     "#   pll_clk<5>: not used on Go (no FT_CLK_OUT)\n"
                     "# V_CLK = inverted clk_pix (an ODDR2). MCU_SCK not on a clock pin.\n", "ucf go clk_8")
    path = os.path.join(SRC, "karabas_%s.ucf" % board)
    pins = open(path).read()
    a = pins.find("# Timing constraints")
    if a >= 0:
        a = pins.rfind("# ----", 0, a)
        pins = pins[:a]
    open(path, "w").write(pins.rstrip("\n") + "\n" + timing)
    print(os.path.normpath(path))


HDMI_PRJ = [l for l in open(os.path.join(SRC, "karabas_minig.prj")).read().splitlines() if "/video/hdmi/" in l]


def prj(board):
    p = open(os.path.join(SRC, "karabas_minig.prj")).read()
    p = sub(p, 'verilog work "rtl/karabas_minig_top.v"', 'verilog work "rtl/karabas_%s_top.v"' % board, "prj top")
    if board == "mini":
        p = sub(p, 'verilog work "../modules/rtl/audio/kg_pcm5102.v"\n',
                'verilog work "../modules/rtl/audio/kg_sigma_delta_dac.v"\n', "prj dac")
    if board == "go":
        for l in HDMI_PRJ:
            p = sub(p, l + "\n", "", "prj hdmi")
    path = os.path.join(SRC, "karabas_%s.prj" % board)
    open(path, "w").write(p)
    print(os.path.normpath(path))


src = open(os.path.join(RTL, "karabas_minig_top.v")).read()
for name, f in (("karabas_mini_top.v", mini), ("karabas_go_top.v", go)):
    out = os.path.join(RTL, name)
    open(out, "w").write(f(src))
    print(os.path.normpath(out))
for board in ("mini", "go"):
    ucf(board)
    prj(board)
