`timescale 1ns / 1ps
`default_nettype none
/*
 dx7_sram.v

 The SRAM of the board (two 2M x 8 chips = one 2M x 16, 10 ns, asynchronous; MD[7:0] / MWR_N[0] / MRD_N[0]
 the low byte) as the frame window of ft2-clone (docs/PLAN.md "Видео"), at the CPU clock (75 MHz). After
 mm_sram.v of core-maximite (the read / write timing of the pins, the video port).

 The CPU sees 32-bit pixels (ARGB, the palette index in bits 31..24); the SRAM keeps a byte per pixel:
 word w of the window (byte address 4 w of the CPU range) = SRAM byte w (halfword w >> 1, the low byte if w is
 even), so a line of the picture is packed for the video.
 - Write (wishbone, one word): the index byte goes into a write FIFO (16) and the write is acked at once;
   the SRAM takes the FIFO in its free clocks, three clocks a byte. Index 0xFF with RGB not 0 (the truecolor
   logo of the About screen) is kept as 0xFD, so that it differs from the background key 0xFF000000.
   A write without byte select 3 changes nothing.
 - Read (a single word, or a line fill of 8 words, CTI 010, wrapping from the word asked first): after the
   FIFO is empty, the 4 halfwords of the 8 pixels of the line (a single read: 1 halfword) are read, then the
   words are acked one a clock as { index, palette[index] } (the palette copy here, pal_* writes).
 - Video: vid_req (a pulse) asks vid_len halfwords from halfword address vid_adr; out as vid_we / vid_wa /
   vid_wd. Served between the CPU transactions, VID_CHUNK halfwords at a time; vid_busy until done.
 - Pages (Ф2, the pattern editor without flicker, src/fw/kg_pat.c): CPU accesses to words >= page_thr go to
   page wpage of the SRAM (page 1 = byte address + 0x100000, out of the CPU range), the rest to page 0; the page
   of a write is taken as it enters the FIFO. The video adds its own page (dx7_video vpage).
 Pins: a halfword read in two clocks (MA from an IOB flip-flop held two clocks, MD into an IOB flip-flop at the
 end of the second); a byte written in three (MA, MD out with /OE off, /WE of the lane low, /WE high).
*/
module dx7_sram #(
	parameter VID_CHUNK = 6'd32
) (
	input wire clk,

	// CPU: word address of the window (4 MB of the CPU range = 1 M pixels)
	input wire wb_cyc,
	input wire wb_stb,
	input wire wb_we,
	input wire [3:0] wb_sel,
	input wire [21:2] wb_adr,
	input wire [2:0] wb_cti,
	input wire [31:0] wb_dat_i,
	output reg [31:0] wb_dat_o = 32'd0,
	output reg wb_ack = 1'b0,

	// the page of the CPU accesses at and above page_thr (word address)
	input wire wpage,
	input wire [21:2] page_thr,

	// the palette copy for the reads (the CPU writes both copies: here and in the video)
	input wire pal_we,
	input wire [7:0] pal_a,
	input wire [23:0] pal_d,

	// video
	input wire vid_req,
	input wire [20:0] vid_adr,
	input wire [8:0] vid_len,
	output reg vid_we = 1'b0,
	output reg [8:0] vid_wa = 9'd0,
	output reg [15:0] vid_wd = 16'd0,
	output wire vid_busy,

	// pins (the top makes the tristate of MD)
	output wire [20:0] MA,
	input wire [15:0] MD_I,
	output wire [15:0] MD_O,
	output wire [15:0] MD_OE_N,
	output wire [1:0] MWR_N,
	output wire [1:0] MRD_N
);

(* IOB = "TRUE" *) reg [20:0] ma_r = 21'd0;
(* IOB = "TRUE" *) reg [1:0] mwr_r = 2'b11;
(* IOB = "TRUE" *) reg [1:0] mrd_r = 2'b00;
(* IOB = "TRUE" *) reg [15:0] md_out = 16'd0;
(* IOB = "TRUE", equivalent_register_removal = "no" *) reg [15:0] md_oe_n = 16'hFFFF;
(* IOB = "TRUE" *) reg [15:0] md_in = 16'd0;

assign MA = ma_r;
assign MWR_N = mwr_r;
assign MRD_N = mrd_r;
assign MD_O = md_out;
assign MD_OE_N = md_oe_n;

// ------------------------------------------------------------------ palette copy

// distributed RAM, read asynchronously: a word of a read is acked in the clock its index is looked up
reg [23:0] pal [0:255];
always @(posedge clk)
	if (pal_we) pal[pal_a] <= pal_d;

// ------------------------------------------------------------------ write FIFO: { page, byte address, byte }

wire cpu_page = wpage && wb_adr >= page_thr;
reg [28:0] wq [0:15];
reg [4:0] wq_w = 5'd0, wq_r = 5'd0;
wire wq_empty = wq_w == wq_r;
wire wq_full = (wq_w[3:0] == wq_r[3:0]) && (wq_w[4] != wq_r[4]);
wire [28:0] wq_head = wq[wq_r[3:0]];
wire wb_req = wb_cyc & wb_stb & ~wb_ack;
wire [7:0] w_idx = (wb_dat_i[31:24] == 8'hFF && wb_dat_i[23:0] != 24'd0) ? 8'hFD : wb_dat_i[31:24];
wire w_take = wb_req & wb_we & ~wq_full;
reg w_pop = 1'b0;
always @(posedge clk) begin
	if (w_take && wb_sel[3]) begin
		wq[wq_w[3:0]] <= { cpu_page, wb_adr[21:2], w_idx };
		wq_w <= wq_w + 5'd1;
	end
	if (w_pop) wq_r <= wq_r + 5'd1;
end

// ------------------------------------------------------------------ the SRAM

localparam [2:0] S_IDLE = 3'd0, S_RD = 3'd1, S_ACK = 3'd2, S_W1 = 3'd3, S_W2 = 3'd4, S_W3 = 3'd5, S_VID = 3'd6;
reg [2:0] st = S_IDLE;
reg [21:2] q_adr = 20'd0;
reg q_line = 1'b0;                // the read is a line fill
reg [2:0] rd_n = 3'd0;            // read: halfwords done (0..4)
reg [2:0] rd_last = 3'd0;         // read: halfwords of the request (1 or 4)
reg ph = 1'b0;                    // read: the second clock of a halfword
reg [7:0] pix [0:7];              // the bytes of the line (a single read: the pair of its halfword)
reg [3:0] ack_n = 4'd0;           // S_ACK: words acked

reg vid_pend = 1'b0;
reg [20:0] v_adr = 21'd0;
reg [8:0] v_left = 9'd0;
reg [8:0] v_n = 9'd0;
reg [5:0] v_run = 6'd0;
reg v_ph = 1'b0;
reg cpu_last = 1'b0;              // the last transaction was the CPU's: video next if pending
assign vid_busy = vid_pend;

// the word of a line fill acked k-th: wrapping from the word asked first
wire [2:0] ack_word = q_adr[4:2] + ack_n[2:0];
wire [7:0] ack_idx = q_line ? pix[ack_word] : pix[0];
wire rd_want = wb_req & ~wb_we & wq_empty;

always @(posedge clk) begin
	wb_ack <= 1'b0;
	vid_we <= 1'b0;
	w_pop <= 1'b0;
	md_in <= MD_I;
	if (vid_req && !vid_pend && vid_len != 9'd0) begin
		vid_pend <= 1'b1;
		v_adr <= vid_adr;
		v_left <= vid_len;
		v_n <= 9'd0;
	end
	if (w_take) wb_ack <= 1'b1;       // a write is acked as it enters the FIFO (never during a read: one master)

	case (st)
	S_IDLE: begin
		md_oe_n <= 16'hFFFF;
		mrd_r <= 2'b00;
		if (vid_pend && (cpu_last || (wq_empty && !rd_want))) begin
			cpu_last <= 1'b0;
			ma_r <= v_adr;
			v_ph <= 1'b0;
			v_run <= VID_CHUNK;
			st <= S_VID;
		end else if (!wq_empty && !w_pop) begin
			cpu_last <= 1'b1;
			ma_r <= { 1'b0, wq_head[28], wq_head[27:9] };
			md_out <= { wq_head[7:0], wq_head[7:0] };
			md_oe_n <= 16'h0000;
			mrd_r <= 2'b11;
			st <= S_W1;
		end else if (rd_want && !w_pop) begin
			cpu_last <= 1'b1;
			q_adr <= wb_adr;
			q_line <= wb_cti == 3'b010;
			ma_r <= wb_cti == 3'b010 ? { 1'b0, cpu_page, wb_adr[21:5], 2'b00 } : { 1'b0, cpu_page, wb_adr[21:3] };
			rd_n <= 3'd0;
			ph <= 1'b0;
			rd_last <= wb_cti == 3'b010 ? 3'd4 : 3'd1;
			st <= S_RD;
		end
	end

	// a halfword every two clocks; md_in holds halfword rd_n - 1 in ph 0 of the next one
	S_RD: begin
		ph <= ~ph;
		if (ph) begin
			rd_n <= rd_n + 3'd1;
			ma_r <= ma_r + 21'd1;
		end
		if (!ph && rd_n != 3'd0) begin
			if (q_line) begin
				pix[{ rd_n[1:0] - 2'd1, 1'b0 }] <= md_in[7:0];
				pix[{ rd_n[1:0] - 2'd1, 1'b1 }] <= md_in[15:8];
			end else begin
				pix[0] <= q_adr[2] ? md_in[15:8] : md_in[7:0];
			end
			if (rd_n == rd_last) begin
				ack_n <= 4'd0;
				st <= S_ACK;
			end
		end
	end

	// a word a clock: { index, palette[index] }
	S_ACK: begin
		wb_dat_o <= { ack_idx, pal[ack_idx] };
		wb_ack <= 1'b1;
		ack_n <= ack_n + 4'd1;
		if (ack_n == (q_line ? 4'd7 : 4'd0)) st <= S_IDLE;
	end

	S_W1: begin
		mwr_r <= wq_head[8] ? 2'b01 : 2'b10;      // the lane of the byte (low active)
		st <= S_W2;
	end
	S_W2: begin
		mwr_r <= 2'b11;
		w_pop <= 1'b1;
		st <= S_W3;
	end
	S_W3: begin
		md_oe_n <= 16'hFFFF;
		mrd_r <= 2'b00;
		st <= S_IDLE;
	end

	// video: a halfword every two clocks, as S_RD
	S_VID: begin
		v_ph <= ~v_ph;
		if (v_ph) begin
			v_adr <= v_adr + 21'd1;
			v_left <= v_left - 9'd1;
			v_run <= v_run - 6'd1;
			ma_r <= v_adr + 21'd1;
		end
		if (!v_ph && v_run != VID_CHUNK) begin
			vid_we <= 1'b1;
			vid_wa <= v_n;
			vid_wd <= md_in;
			v_n <= v_n + 9'd1;
			if (v_left == 9'd0) vid_pend <= 1'b0;
			if (v_left == 9'd0 || v_run == 6'd0) st <= S_IDLE;
		end
	end
	default: st <= S_IDLE;
	endcase
end

endmodule
