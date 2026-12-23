// Simulation only: rtl/sport_out.sv's line straight into rtl/sport_in.sv,
// on audio_clocks.sv's count, for test_tb_sport_loop.py. The words to send
// are taken at count 127, as every caller of sport_out.sv takes them
// (to_frames.sv, scope_burst.sv, snapshot.sv, patterns.sv).
//
// The SHARC's SPORTs run one format both ways (src/dsp/board.c: 32-bit
// I2S, 0x004189F0 to receive, the same with SPTRAN, 0x024189F0, to
// send), so a pair as sport_out.sv sends it is a pair as the SHARC sends
// one on SPORT2A: sport_in.sv has to give back the same pairs.
`default_nettype none

module tb_sport_loop (
    input  logic        clk,            // MCLK
    input  logic [31:0] w0,             // the next pair, taken at count 127
    input  logic [31:0] w1,
    output logic [7:0]  count,          // audio_clocks.sv's
    output logic [31:0] sent0 = '0,     // the pair on the line now
    output logic [31:0] sent1 = '0,
    output logic [31:0] slot0,          // sport_in.sv's
    output logic [31:0] slot1,
    output logic        got
);
    logic sd;
    /* verilator lint_off UNUSEDSIGNAL */
    logic bclk, frm;
    /* verilator lint_on UNUSEDSIGNAL */

    audio_clocks div (.clk, .bclk, .frm, .count);
    always_ff @(posedge clk)
        if (count == 8'd127) begin
            sent0 <= w0;
            sent1 <= w1;
        end
    sport_out so (.clk, .count, .slot0(sent0), .slot1(sent1), .sd);
    sport_in si (.clk, .count, .sd, .slot0, .slot1, .got);
endmodule

`default_nettype wire
