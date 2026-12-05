`timescale 1ns / 1ps
`default_nettype none
/*
 dx7_video.v

 The picture of the DX7 core: 640 x 480, a byte per pixel (the palette index) packed in the SRAM (dx7_sram.v),
 the whole 640 x 480 at 60 Hz (clk_pix 25 MHz, 800 x 525). karabas: ft2_video.v of core-ft2 (632 x 400 there). Syncs high active (the OSD overlay wants them so; the top makes them negative for HDMI) and always
 present, de the 640 x 480 window. After mm_video.v of core-maximite.

 - Row y of the picture = 320 halfwords from vbase + 320 y (halfword address; halfword k = pixels 2k (low byte)
   and 2k + 1). Row y is fetched while screen row y - 1 is shown (row 0: in the last row of the vertical blank),
   into line buffer y & 1 (one RAMB16).
 - Palette: 256 x 24 RGB (block RAM; the CPU writes it in clk_sys: pal_we / pal_a / pal_d).
 - Cursor (ft2-clone "Hardware mouse"): 32 x 32, 2 bits a pixel (0 transparent, 1 black, 2 white, 3 the
   inverse of the picture), 64 words of 16 pixels (word 2 row + half, pixel 0 in bits 1..0), written by the CPU
   (cur_we / cur_a / cur_d); its top left at (cur_x, cur_y) of the picture (signed: it may start outside),
   shown while cur_on. The position is taken at the start of each frame.
 - frame_t toggles at the end of the picture (row 480): the CPU waits for the frame there.
 show = 0 (the CPU not running): black. Output: 3 clocks after the counters, with its syncs.
*/
module dx7_video (
	input wire clk_sys,
	output reg vid_req = 1'b0,
	output reg [20:0] vid_adr = 21'd0,
	output wire [8:0] vid_len,
	input wire vid_we,
	input wire [8:0] vid_wa,
	input wire [15:0] vid_wd,
	input wire vid_busy,
	input wire [20:0] vbase,                   // halfword address of row 0 (clk_sys)
	input wire vpage,                          // rows >= vpage_row from SRAM page 1 (+0x80000 halfwords), clk_sys
	input wire [8:0] vpage_row,
	input wire show,                           // clk_sys
	input wire pal_we,                         // clk_sys
	input wire [7:0] pal_a,
	input wire [23:0] pal_d,
	input wire cur_we,                         // clk_sys
	input wire [5:0] cur_a,
	input wire [31:0] cur_d,
	input wire signed [10:0] cur_x,            // clk_sys, taken at the frame start
	input wire signed [10:0] cur_y,
	input wire cur_on,
	output reg frame_t = 1'b0,                 // clk_pix: toggles at the end of the picture

	input wire clk_pix,
	output reg [23:0] rgb = 24'd0,
	output reg hs = 1'b0,
	output reg vs = 1'b0,
	output reg de = 1'b0
);

localparam H_TOTAL = 800, H_VIS = 640, H_SYNC0 = 656, H_SYNC1 = 752;
localparam V_TOTAL = 525, V_VIS = 480, V_SYNC0 = 490, V_SYNC1 = 492;
localparam H_PIC0 = 0, H_PIC1 = 640, V_PIC0 = 0, V_PIC1 = 480;
localparam ROW_HW = 320;

assign vid_len = ROW_HW;

// ------------------------------------------------------------------ counters (clk_pix)

reg [9:0] h = 10'd0, v = 10'd0;
reg req_t = 1'b0;                              // toggled for each row to fetch
reg [8:0] req_row = 9'd0;
wire [9:0] v_next = (v == V_TOTAL - 1) ? 10'd0 : v + 10'd1;   // the screen row after this one
wire [9:0] v_rel = v_next - V_PIC0;
always @(posedge clk_pix) begin
	if (h == H_TOTAL - 1) begin
		h <= 10'd0;
		v <= (v == V_TOTAL - 1) ? 10'd0 : v + 10'd1;
	end else
		h <= h + 10'd1;
	// the fetch of row y at the start of the screen row before V_PIC0 + y (row 0: the last row of the frame)
	if (h == 10'd0 && v_next >= V_PIC0 && v_next < V_PIC1) begin
		req_row <= v_rel[8:0];
		req_t <= ~req_t;
	end
	if (h == 10'd0 && v == V_PIC1)
		frame_t <= ~frame_t;
end

// ------------------------------------------------------------------ fetch (clk_sys)

wire req_s;
kg_sync #(.W(1)) sync_req (.clk(clk_sys), .d(req_t), .q(req_s));
reg req_p = 1'b0;
reg buf_w = 1'b0;
always @(posedge clk_sys) begin
	req_p <= req_s;
	vid_req <= 1'b0;
	if (req_s != req_p) begin
		// req_row is stable: it changed with the toggle two clk_sys syncs ago
		buf_w <= req_row[0];
		vid_adr <= vbase + { 12'd0, req_row } * ROW_HW + ((vpage && req_row >= vpage_row) ? 21'h80000 : 21'd0);
		vid_req <= 1'b1;
	end
end

// the line buffers: { row & 1, halfword } (written in clk_sys, read in clk_pix)
reg [15:0] lbuf [0:1023];
always @(posedge clk_sys)
	if (vid_we) lbuf[{ buf_w, vid_wa }] <= vid_wd;

// ------------------------------------------------------------------ palette, cursor (written in clk_sys)

reg [23:0] pal [0:255];
always @(posedge clk_sys)
	if (pal_we) pal[pal_a] <= pal_d;

reg [31:0] cur [0:63];                         // distributed RAM, read asynchronously
always @(posedge clk_sys)
	if (cur_we) cur[cur_a] <= cur_d;

// the cursor position and the show flag into clk_pix (quasi static: taken at the frame start)
wire [22:0] cur_s;
kg_sync #(.W(23)) sync_cur (.clk(clk_pix), .d({ cur_on, cur_x, cur_y }), .q(cur_s));
wire show_s;
kg_sync #(.W(1)) sync_show (.clk(clk_pix), .d(show), .q(show_s));
reg c_on = 1'b0;
reg signed [10:0] c_x = 11'sd0, c_y = 11'sd0;

// ------------------------------------------------------------------ pixels (clk_pix)

// clock 1: the line buffer (and the cursor position); clock 2: the palette, the cursor pixel; clock 3: out
wire in_pic = h >= H_PIC0 && h < H_PIC1 && v >= V_PIC0 && v < V_PIC1;
wire [9:0] px = h - H_PIC0;
wire [9:0] py_w = v - V_PIC0;
wire [8:0] py = py_w[8:0];
reg [15:0] lb_q = 16'd0;
reg [9:0] h1 = 10'd0, h2 = 10'd0;
reg [9:0] v1 = 10'd0, v2 = 10'd0;
reg pic1 = 1'b0, pic2 = 1'b0;
reg odd1 = 1'b0;
reg [1:0] cp2 = 2'd0;
reg [23:0] pal_q = 24'd0;
reg cin1 = 1'b0;
reg [4:0] cdx1 = 5'd0, cdy1 = 5'd0;

wire signed [11:0] dx = $signed({ 2'b00, px }) - $signed({ c_x[10], c_x });
wire signed [11:0] dy = $signed({ 3'b000, py }) - $signed({ c_y[10], c_y });
wire c_in = c_on && dx >= 0 && dx < 32 && dy >= 0 && dy < 32;
wire [31:0] cur_w = cur[{ cdy1, cdx1[4] }];
wire [1:0] cur_p = cur_w[{ cdx1[3:0], 1'b0 } +: 2];

always @(posedge clk_pix) begin
	if (h == 10'd0 && v == 10'd0) begin
		c_on <= cur_s[22];
		c_x <= cur_s[21:11];
		c_y <= cur_s[10:0];
	end
	// stage 0 -> 1
	lb_q <= lbuf[{ py[0], px[9:1] }];
	odd1 <= px[0];
	pic1 <= in_pic && show_s;
	cin1 <= c_in;
	cdx1 <= dx[4:0];
	cdy1 <= dy[4:0];
	h1 <= h; v1 <= v;
	// stage 1 -> 2
	pal_q <= pal[odd1 ? lb_q[15:8] : lb_q[7:0]];
	cp2 <= cin1 ? cur_p : 2'd0;
	pic2 <= pic1;
	h2 <= h1; v2 <= v1;
	// out
	if (!pic2) rgb <= 24'd0;
	else case (cp2)
		2'd1: rgb <= 24'h000000;
		2'd2: rgb <= 24'hFFFFFF;
		2'd3: rgb <= ~pal_q;
		default: rgb <= pal_q;
	endcase
	hs <= h2 >= H_SYNC0 && h2 < H_SYNC1;
	vs <= v2 >= V_SYNC0 && v2 < V_SYNC1;
	de <= h2 < H_VIS && v2 < V_VIS;
end

endmodule
