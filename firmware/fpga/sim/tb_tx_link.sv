// Simulation only: trx.sv's transmit chain from the SPORT2A pin to the DAC
// pins (audio_clocks, sport_in, the MCLK toggle, tx), with X_T9 and MCLK
// both driven by the testbench (MCLK as pll_mclk.sv's output: X_T9 x 4 / 21
// once locked, anything while locking), and the line driven by a model of
// the SHARC's SPORT2A (test_tb_tx_link.py).
`default_nettype none

module tb_tx_link (
    input  logic        X_T9,           // the TCXO, 64.512 MHz
    input  logic        MCLK,           // pll_mclk.sv's 12.288 MHz
    input  logic        sd,             // DFX_TXIF
    input  logic [31:0] inc,            // fp_freq.sv's step
    input  logic        on,             // the 00 word's transmit bit (ton)
    output logic [7:0]  count,          // audio_clocks.sv's
    output logic        tnew,
    output logic        ttog_o,
    output logic [11:0] code            // to the DAC
);
    logic [31:0] tslot0, tslot1;
    logic        ttog = 1'b0;
    /* verilator lint_off UNUSEDSIGNAL */
    logic        bclk, frm;
    /* verilator lint_on UNUSEDSIGNAL */

    assign ttog_o = ttog;
    // as trx.sv
    audio_clocks div (.clk(MCLK), .bclk, .frm, .count);
    sport_in txif (.clk(MCLK), .count, .sd, .slot0(tslot0), .slot1(tslot1), .got(tnew));
    always_ff @(posedge MCLK)
        if (tnew)
            ttog <= ~ttog;
    tx txc (.clk(X_T9), .tog(ttog), .slot0(tslot0), .slot1(tslot1), .inc, .on,
            .vu_ok(1'b1), .fix_step(24'd0), .fix_iq(1'b0), .code);
endmodule

`default_nettype wire
