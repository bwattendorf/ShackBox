// Step 12 of docs/fpga/PLAN.md: the transmitter, at the TCXO's clock
// (X_T9, the DAC's clock too). The SHARC's transmit IF (sport_in.sv: 48
// kHz, slot 0 I, slot 1 Q, 32 bits) goes up to 64.512 MHz (cic_interp.sv,
// R 1344), to the frequency the sub-CPU sends (fp_freq.sv, as the
// receiver), and out to the AD9706 as 12-bit offset binary (its register
// 2 = 0, as stock's SHARC writes it).
//
// Full scale: |z| = 1 from the SHARC is 0.742 of the DAC's full scale
// (the CIC's gain, 1344^4 / 2^42).
//
// The DAC gets mid-scale (no current change: no RF) unless all of these:
// - the ARM's 00 word has its transmit bit (23) set (rspi_word.sv);
// - frames came from the SHARC within the last 2^16 clocks (1 ms): a
//   watchdog, should the SPORT stop;
// - the frequency is below 25 MHz. From 25 MHz up the sub-CPU's word is
//   the receiver's IF, not the frequency, and the transmit IF for 28 MHz,
//   50 MHz, 144 and 430 MHz is not known yet: nothing goes out there,
//   unless vu_ok (a test).
//
// new comes from MCLK's domain with slot0 and slot1, which then stand for
// a whole frame (1344 of our clocks); its toggle is taken through two
// flip-flops, and the slots when it has changed.
//
// The CICs do not tick on that: trx.sdc leaves the crossing untimed, so
// the toggle can be taken a clock early or late, frame by frame, and
// cic_interp.sv must have its ticks exactly 1344 clocks apart. They come
// from our own frame counter (ph), half a frame after the toggle.
//
// While the transmit bit is off, a toggle more than 2 clocks off the
// counter's 0 (the first, the MCLK PLL locking, frames stopped and back)
// sets the counter to it and clears the CICs, and they are held clear
// once the bit has been off for 1024 clocks (16 us), so each
// transmission starts from 0.
// While it is on, nothing re-phases or clears them: the counter keeps
// ticking them exactly 1344 clocks apart whatever the toggle does (a
// toggle that wandered half a frame would at worst repeat or skip one
// sample, a bounded error), and a short drop of the bit only mutes the
// DAC for as long as it lasts, as in the shipped tx.sv. (The first
// version of this, fpga-fix2-txcic, also re-phased and cleared them
// while transmitting, on a toggle more than 2 clocks off or the bit low
// for a single clock: 104 us without output each time. On the radio
// that build gave no RF at all, FORL 1-4 against the shipped 30-61,
// 2026-12-20.)
`default_nettype none

module tx (
    input  logic        clk,            // X_T9, 64.512 MHz
    input  logic        tog,            // flips with each frame (MCLK's domain)
    /* verilator lint_off UNUSEDSIGNAL */
    input  logic [31:0] slot0,          // I: its top 18 bits taken
    input  logic [31:0] slot1,          // Q
    /* verilator lint_on UNUSEDSIGNAL */
    input  logic [31:0] inc,            // fp_freq.sv's step
    input  logic        on,             // the 00 word's transmit bit
    input  logic        vu_ok,          // a test: also from 25 MHz up (trx.sv's word 1B)
    input  logic [23:0] fix_step,       // a test: not 0, the frequency instead of inc (trx.sv's word 1D)
    input  logic        fix_iq,         // a test: a constant I = 0.25 instead of the SHARC's (word 1C)
    output logic [11:0] code = 12'h800  // to the DAC: DB11 .. DB0
);
    localparam logic [31:0] INC_25M = 32'd1664406349;   // 25 MHz: 25e6 * 2^32 / 64.512e6

    logic [2:0]         t = '0;
    logic               tick;           // the toggle has flipped: xi, xq new
    logic [10:0]        ph = '0;        // our frame counter: 0 .. 1343
    logic               near;           // a toggle now is within 2 clocks of ph's 0
    logic               ctick = 1'b0;   // the CICs' tick: exactly 1344 clocks apart
    logic               clr = 1'b1;     // the CICs to 0
    logic [9:0]         offc = '1;      // clocks the transmit bit has been off (stops at the top)
    logic signed [17:0] xi = '0, xq = '0, yi, yq;
    /* verilator lint_off UNUSEDSIGNAL */
    logic signed [17:0] y;              // its top 12 bits to the DAC, dithered
    logic signed [18:0] yd = '0;
    /* verilator lint_on UNUSEDSIGNAL */
    logic [16:0]        idle = '1;      // clocks since the last frame (stops at the top)
    logic               live;
    logic [31:0]        f;              // the frequency used: inc, or the test's
    // The dither: 0 .. 63, a new one each clock, added below the DAC's step
    // before the cut. SSB's peak is 0.03 of full scale, 46 steps, so its
    // quiet parts are under one step: cut plainly they came out as a square
    // wave of one step, a floor near -35 dB with a carrier (#218). With a
    // whole step of random added, the mean of the code is the signal itself
    // and the error is noise over all of 0 .. 32 MHz. A 0 stays a 0 (0 .. 63
    // under the step), so silence and the muted DAC are as before.
    // x^31 + x^28 + 1, six steps a clock.
    logic [30:0]        lfsr = 31'h2A5C_96E1;
    logic [5:0]         rnd;

    assign rnd = lfsr[30:25] ^ lfsr[27:22];

    assign tick = t[2] != t[1];
    assign near = ph >= 11'd1342 || ph <= 11'd2;
    assign f = fix_step != 0 ? {fix_step, 8'd0} : inc;
    assign live = on && !idle[16] && (f < INC_25M || vu_ok);

    always_ff @(posedge clk) begin
        t <= {t[1:0], tog};
        ph <= ph == 11'd1343 ? 11'd0 : ph + 11'd1;
        ctick <= ph == 11'd671;
        if (on)
            offc <= '0;
        else if (offc != '1)
            offc <= offc + 10'd1;
        clr <= !on && offc == '1;
        if (tick) begin
            xi <= fix_iq ? 18'sd32768 : slot0[31:14];
            xq <= fix_iq ? 18'sd0 : slot1[31:14];
            idle <= '0;
            if (!near && !on) begin
                ph <= 11'd1;            // this clock is ph's 0 from now on
                clr <= 1'b1;            // (the bit is off: the DAC is muted)
            end
        end else if (!idle[16])
            idle <= idle + 17'd1;
        lfsr <= {lfsr[24:0], rnd};
        yd <= 19'(y) + 19'(signed'({1'b0, rnd}));
        if (!live)
            code <= 12'h800;
        else if (yd > 19'sd131071)      // the top: stopped, not wrapped
            code <= 12'hFFF;
        else
            code <= {~yd[17], yd[16:6]};
    end

    cic_interp ci (.clk, .clr, .tick(ctick), .x(xi), .y(yi));
    cic_interp cq (.clk, .clr, .tick(ctick), .x(xq), .y(yq));
    tx_mix mix (.clk, .inc(f), .i(yi), .q(yq), .y);
endmodule

`default_nettype wire
