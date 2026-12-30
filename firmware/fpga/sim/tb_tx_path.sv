// Simulation only: the transmit chain as rtl/trx.sv wires it, from the
// SPORT2A line to the DAC's code, for test_tb_tx_path.py: sport_in.sv on
// MCLK, its got flipping ttog, tx.sv at X_T9 (vu_ok 1, no test inputs, as
// in trx.sv). The SHARC is stood in for by sport_out.sv: its SPORTs run
// one format both ways (src/dsp/board.c), and the pair to send is taken
// at count 127, as sport_out.sv's callers take theirs.
`default_nettype none

module tb_tx_path (
    input  logic        mclk,           // MCLK, X_T9 x 4 / 21 (pll_mclk.sv)
    input  logic        clk,            // X_T9
    input  logic [31:0] w0,             // the SHARC's next pair: Re z,
    input  logic [31:0] w1,             // and -Im z (src/dsp/tx.c)
    input  logic [31:0] inc,            // fp_freq.sv's step
    input  logic        on,             // the 00 word's transmit bit
    output logic [7:0]  count,          // audio_clocks.sv's
    output logic [11:0] code            // to the DAC
);
    logic [31:0] sent0 = '0, sent1 = '0, tslot0, tslot1;
    logic        sd, tnew, ttog = 1'b0;
    /* verilator lint_off UNUSEDSIGNAL */
    logic        bclk, frm;
    /* verilator lint_on UNUSEDSIGNAL */

    audio_clocks div (.clk(mclk), .bclk, .frm, .count);
    always_ff @(posedge mclk)
        if (count == 8'd127) begin
            sent0 <= w0;
            sent1 <= w1;
        end
    sport_out sharc (.clk(mclk), .count, .slot0(sent0), .slot1(sent1), .sd);

    // as trx.sv
    sport_in txif (.clk(mclk), .count, .sd, .slot0(tslot0), .slot1(tslot1), .got(tnew));
    always_ff @(posedge mclk)
        if (tnew)
            ttog <= ~ttog;
    tx txc (.clk, .tog(ttog), .slot0(tslot0), .slot1(tslot1), .inc, .on,
            .vu_ok(1'b1), .fix_step(24'd0), .fix_iq(1'b0), .code);
endmodule

`default_nettype wire
