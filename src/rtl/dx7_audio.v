`timescale 1ns / 1ps
`default_nettype none
/*
 dx7_audio.v (copy of mm_audio.v of core-maximite)

 The sound of the board (Ф1): the line in and the MIDI synth SAM2695 of the board through the PCM1808 ADC
 (slave mode: ADC_CLK = clk_a = 256 fs, fs 97.7 kHz from i2s_transceiver, as core-doom doom_audio.v), x
 adc_gain / 2 (the SAM2695 is quiet: x2 by default), saturated to 16 bits for the PCM5102, HDMI and the
 peaks. The sound of the core (the voice engine, Ф3; 0 until then) is added: its pair is
 taken with the toggle of pcm_t (synchronised here; the pair is stable for a whole sample around it).
 adc_gain 0: the ADC is clocked (its BCK / LRCK run) but not heard (the tops of ft2: a hum from it, 2026-12-02).
*/
module dx7_audio (
	input wire clk_a,                     // 25 MHz
	input wire reset,
	output wire adc_bck,
	output wire adc_lrck,
	input wire adc_dout,
	input wire [2:0] adc_gain,            // x adc_gain / 2
	input wire signed [15:0] pcm_l,       // clk_sys, with pcm_t
	input wire signed [15:0] pcm_r,
	input wire pcm_t,
	output reg signed [15:0] snd_l = 16'sd0,
	output reg signed [15:0] snd_r = 16'sd0
);

wire [23:0] adc_l24, adc_r24;
i2s_transceiver adc (
	.reset_n(~reset),
	.mclk(clk_a),
	.sclk(adc_bck),
	.ws(adc_lrck),
	.sd_tx(),
	.sd_rx(adc_dout),
	.l_data_tx(24'b0),
	.r_data_tx(24'b0),
	.l_data_rx(adc_l24),
	.r_data_rx(adc_r24)
);
wire signed [15:0] adc_l = adc_l24[23:8];
wire signed [15:0] adc_r = adc_r24[23:8];
wire t_s;
kg_sync #(.W(1)) sync_t (.clk(clk_a), .d(pcm_t), .q(t_s));
reg t_p = 1'b0;
reg signed [15:0] m_l = 16'sd0, m_r = 16'sd0;
always @(posedge clk_a) begin
	t_p <= t_s;
	if (t_s != t_p) begin m_l <= pcm_l; m_r <= pcm_r; end
end
wire signed [20:0] mix_l = ((adc_l * $signed({ 1'b0, adc_gain })) >>> 1) + m_l;
wire signed [20:0] mix_r = ((adc_r * $signed({ 1'b0, adc_gain })) >>> 1) + m_r;
always @(posedge clk_a) begin
	snd_l <= (mix_l > 21'sd32767) ? 16'sh7FFF : (mix_l < -21'sd32768) ? 16'sh8000 : mix_l[15:0];
	snd_r <= (mix_r > 21'sd32767) ? 16'sh7FFF : (mix_r < -21'sd32768) ? 16'sh8000 : mix_r[15:0];
end

endmodule
