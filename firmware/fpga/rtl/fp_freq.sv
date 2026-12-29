// The receive frequency, as stock's FPGA gets it: from the sub-CPU on the
// front-unit serial lines (docs/ic705/DSP.md, "The full frequency goes to
// the sub-CPU"; checked on the radio 2026-12-14: with stock's FPGA the I/Q
// moves by 50 and 90 Hz while the SHARC's 13 word stays the same).
//
// The sub-CPU (its USART1, synchronous: CR2 CLKEN, CPOL 0, CPHA 0, LBCL;
// its program at 0x080025AA) sends 4 bytes after every change, about 2
// MHz: FP_CLK low when idle, a bit taken as FP_CLK rises, each byte LSB
// first, the bytes big-endian. When the last bit is out it raises FP_STB
// (0x0800288E), and lowers it later. Below 25 MHz the word is the
// frequency in Hz (00 D7 38 EA = 14 104 810); from 25 MHz up it is
// 25.170192 MHz + the frequency's part below 1 MHz (the front end mixes
// those down): either way, where the NCO goes.
//
// All three lines are taken into the ADC's clock (64.512 MHz, about 32
// samples a bit) through two flip-flops. FP_CLK and FP_STB count as
// changed only once they have read the same for 6 samples (93 ns; half a
// bit is about 250 ns): without that a spike of 20 ns on either was one
// more bit, or a strobe within the word, and the receiver (and the
// transmitter, which has its own copy of this) stayed on a frequency MHz
// away until the next change [HW, 2026-12-29: deaf after about 1 retune in
// 150 on 162 MHz; ShackBox issue #162]. The last 32 bits are kept, and
// FP_STB's rising edge takes them, if at least 32 came since the last one
// and the word is within what the ADC sees; else the step stays. Then the
// NCO's step:
//   inc = hz * 2^32 / 64.512 MHz = (hz * K + 2^23) >> 24,
//   K = round(2^56 / 64 512 000)
// 26 bits of hz (to 67 MHz) are enough: the ADC sees 0 .. 32.256 MHz.
// Until the first word, inc is 0.
`default_nettype none

module fp_freq (
    input  logic        clk,            // pll_dco.sv's, 64.512 MHz
    input  logic        FP_CLK,
    input  logic        FP_TXD,
    input  logic        FP_STB,
    output logic [31:0] inc = '0
);
    localparam logic [30:0] K = 31'd1116964193;

    logic [6:0]  ck = '0, stb = '0;     // [1] in step, [6:2] older
    logic        ck_on = '0, stb_on = '0;       // the lines without their spikes
    logic [1:0]  txd = '0;
    logic [5:0]  count = '0;            // bits since the last strobe, 32 at most
    logic [31:0] bits = '0;             // the newest bit in bit 31
    logic [25:0] hz = '0;
    logic [56:0] prod = '0;

    always_ff @(posedge clk) begin
        ck  <= {ck[5:0], FP_CLK};
        stb <= {stb[5:0], FP_STB};
        txd <= {txd[0], FP_TXD};
        if (&ck[6:1])
            ck_on <= 1'b1;
        else if (~|ck[6:1])
            ck_on <= 1'b0;
        if (&stb[6:1])
            stb_on <= 1'b1;
        else if (~|stb[6:1])
            stb_on <= 1'b0;
        if (&ck[6:1] && !ck_on) begin   // FP_TXD stands to FP_CLK's fall: still this bit's
            bits <= {txd[1], bits[31:1]};
            if (!count[5])
                count <= count + 6'd1;
        end
        // after 32 bits: bits[7:0] the first byte (the top one) .. bits[31:24] the last
        if (&stb[6:1] && !stb_on) begin
            count <= '0;
            if (count[5] && bits[7:2] == '0)
                hz <= {bits[1:0], bits[15:8], bits[23:16], bits[31:24]};
        end
        prod <= hz * K;
        inc <= 32'((prod + (57'd1 << 23)) >> 24);
    end
endmodule

`default_nettype wire
