# cloud/radio-research

Task (Bruce, 2026-12-21): research only, from public sources, on porting
ShackBox to the IC-7100, IC-7110 and IC-9700.

Result: [docs/RADIO_RESEARCH.md](../RADIO_RESEARCH.md).

Done:
- Hardware, firmware update, boot and community work for each radio, with
  a confidence tag on every fact and a sources table (URLs, read
  2026-12-21).
- Port size estimates (marked as estimates) and the order to look at them:
  IC-9700 first (same RZ/A1 firmware family as the 705, unsigned MD5
  packages, a community custom bootloader already runs on it), IC-7110
  after it ships (signing unknown), IC-7100 last.

Not done / not possible here:
- No Icom firmware or updater file was downloaded or analysed; no service
  manual was read (they are only on unofficial sites). CPU and DSP part
  numbers for the IC-7100 and IC-7110, and the IC-9700's FPGA and DSP
  parts, stay unknown.
- No FCC filing with internal photos exists for the IC-7100 or IC-9700
  (amateur-only radios); the IC-7110 may get one (it has Wi-Fi/BT).
- sq6emm's IC9700_FLASH_LAYOUT.md itself was not reached (only its summary
  in our copy of the decoder README).
- No code was written; nothing touched firmware/, site/ or CLAUDE.md.
