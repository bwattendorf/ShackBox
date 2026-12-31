// The NCO and the mixer (fpga/model/ddc.py has them bit for bit).
//
// The phase steps by inc each clock (32 bits). One table of 4096 18-bit
// values, cos(2 pi a / 4096) * (2^17 - 1) (nco_cos.hex, made by ddc.py),
// gives both: cos at the phase's top 12 bits, sin a quarter turn back:
// sin(x) = cos(x - 90 degrees).
//   i = s * cos / 2^16,  q = s * sin / 2^16, rounded
// A tone of amplitude A comes out at baseband with amplitude A (the 2 of
// 2 cos x cos y = cos(x - y) + ... is the 2^16 instead of 2^17).
//
// Rounded, not cut off: a >>> 16 alone is half a step low on average, a
// constant in I and Q that is heard in CW as a steady tone at the pitch,
// on every frequency (issue #229). Half a step up needs only the first
// bit dropped; a register of its own keeps the multiplier's.
//
// I + jQ = s e^(+j phase): a station above the tuned frequency comes out at
// a negative frequency, the mirrored spectrum stock's FPGA sends
// (docs/ic705/DSP.md, "The main receiver's IQ"), so the SHARC's code takes
// it as it is.
//
// Sample s of clock n meets the table value of the phase at clock n; i
// and q follow three clocks later.
`default_nettype none

module ddc_mix (
    input  logic               clk,
    input  logic [31:0]        inc,
    input  logic signed [15:0] s,
    output logic signed [17:0] i = '0,
    output logic signed [17:0] q = '0
);
    logic signed [17:0] cos_rom [0:4095];
    initial $readmemh("nco_cos.hex", cos_rom);

    logic [31:0]        phase = '0;
    logic [11:0]        a;
    logic signed [17:0] c = '0, sn = '0;
    logic signed [15:0] s1 = '0;
    /* verilator lint_off UNUSEDSIGNAL */
    logic signed [33:0] pi = '0, pq = '0;       // the low 15 bits dropped
    /* verilator lint_on UNUSEDSIGNAL */

    assign a = phase[31:20];

    always_ff @(posedge clk) begin
        phase <= phase + inc;
        c  <= cos_rom[a];
        sn <= cos_rom[a - 12'd1024];
        s1 <= s;
        pi <= s1 * c;
        pq <= s1 * sn;
        i  <= $signed(pi[33:16]) + $signed({17'd0, pi[15]});
        q  <= $signed(pq[33:16]) + $signed({17'd0, pq[15]});
    end
endmodule

`default_nettype wire
