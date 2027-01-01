# eeprom_backup

Backs up the IC-705's two calibration/settings EEPROMs (IC705 and IC706,
128 KiB each) with no programmer, through Open705's read-only console
command `eeprom ADDR COUNT`, over Wi-Fi (TCP 7050) or the USB serial
console. Reads everything twice, saves only if both reads match, and
writes `eeprom_logical.bin` (the stock firmware's address space), the two
raw chip images `IC705_EEPROM.bin` and `IC706_EEPROM.bin` (de-interleaved
with the 64-byte stripe map from Open705's `src/drivers/eeprom.c`), and
`SHA256SUMS`.

    python3 eeprom_backup.py --tcp IC705.local [--password PW] [--out DIR]
    python3 eeprom_backup.py --serial /dev/ttyACM0 [--out DIR]   # needs pyserial: python -m pip install pyserial

Tested only against a fake console that mimics Open705's output (random
image; the logical file and both chip images checked byte for byte against
the eeprom.c mapping; with and without a console password). NOT yet run on
a real radio. Writing the chip images back still needs a programmer and is
untried; this covers the EEPROMs only, not the 16 MiB main flash.
