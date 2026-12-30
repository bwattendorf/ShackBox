// One serial data line from a SHARC SPORT, the mirror of sport_out.sv:
// the transmit IF the SHARC sends on SPORT2A (DFX_TXIF), in the format
// our SHARC program sets its transmitters to (src/dsp/board.c, 32-bit
// I2S, our BCLK and FRM; its receivers' format): two 32-bit slots a
// frame, MSB first, one BCLK after FRM changes, slot 0 while FRM is low,
// slot 1 while it is high. The SHARC changes the line as BCLK falls; it
// is taken as BCLK rises.
//
// A frame is sport_out.sv's: FRM low, then high, count 128 to count 127.
// The SHARC's DMA sends its buffer word by word, the left slot (FRM low)
// first, so the pair it writes (I, then Q: src/dsp/main.c) is a slot 0
// and the slot 1 after it, as sport_out.sv sends a pair the other way.
//
// count is audio_clocks.sv's: BCLK is count[1], FRM is ~count[7]. The
// line goes through one flip-flop first (it comes from the SHARC's clock
// domain), then a bit is taken at count[1:0] = 10, where BCLK has just
// risen in the delayed copy. With the one-bit delay slot 0's 32 bits are
// BCLKs 33 .. 64 (FRM low, count 128 .. 255; the 64th is BCLK 0 of the
// next turn) and its slot 1's are BCLKs 1 .. 32 of that next turn (FRM
// high, count 0 .. 127; the 32nd is count 128 .. 131). So when that last
// bit is in, at count 131, the register holds slot 0 then slot 1: both
// are taken there, and got pulses for one clock. (Taken at count 3, as
// before 2026-12-20, slot 1 was the one sent before slot 0: Q a frame
// late against I, the other sideband only tan(pi f / 48 kHz) down.)
`default_nettype none

module sport_in (
    input  logic        clk,            // MCLK
    input  logic [7:0]  count,          // audio_clocks.sv's
    input  logic        sd,             // the data line
    output logic [31:0] slot0 = '0,
    output logic [31:0] slot1 = '0,
    output logic        got = 1'b0
);
    logic        sd1 = 1'b0;
    logic [63:0] sr = '0;

    always_ff @(posedge clk) begin
        sd1 <= sd;
        got <= 1'b0;
        if (count[1:0] == 2'b10)
            sr <= {sr[62:0], sd1};
        if (count == 8'd131) begin
            slot0 <= sr[63:32];
            slot1 <= sr[31:0];
            got   <= 1'b1;
        end
    end
endmodule

`default_nettype wire
