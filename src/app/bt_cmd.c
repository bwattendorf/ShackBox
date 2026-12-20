/* The console's Bluetooth search and pairing, APP.BIN's part of "bt"
 * (remote/dsp_cmd.c calls it for what it does not know itself; BOOT.BIN
 * starts no BT task, so it has none of this):
 *
 *   bt scan [S] [0|1|all]   search S seconds (5..60, 20) with 02 00, 02 01
 *                           or both (all, the default; 0..7 for research)
 *   bt scan stop
 *   bt found [clear]        what it found; clear: the list's memory back
 *   bt pair N | pair stop   pair with the Nth found
 *   bt accept [PIN]         yes to its question (with the PIN if a PIN
 *   bt reject               was asked), or no
 *
 * Every address printed masked to its last 2 bytes, as in the log: the
 * console's text may be kept. */
#include <stdint.h>
#include "bt.h"
#include "bt_frames.h"
#include "remote.h"

int bt_cmd_more(int argc, char **argv)
{
    if (same_text(argv[0], "scan")) {
        int secs = BT_SCAN_SECS, modes = BT_SCAN_MODES, ok = 1;

        if (argc == 2 && same_text(argv[1], "stop")) {
            bt_scan_stop();
            return CMD_OK;
        }
        if (argc >= 2)
            secs = (int)parse_number(argv[1], 10, &ok);
        if (argc >= 3 && !same_text(argv[2], "all")) {
            int m = (int)parse_number(argv[2], 10, &ok);

            if (m < 0 || m > 7)
                ok = 0;
            modes = 1 << (m & 7);
        }
        if (!ok || argc > 3 || secs < 1)
            return CMD_USAGE;
        if (bt_scan(secs, modes) < 0)
            say(bt.on && bt.booted ? "busy: a search runs\n" : "Bluetooth is not on (bt on)\n");
        else
            say("searching (02 m, m in mask %02x), up to %d s each; \"bt found\" for the list\n",
                modes, secs < 5 ? 5 : secs > 60 ? 60 : secs);
    } else if (same_text(argv[0], "found")) {
        int dropped, n;

        if (argc == 2 && same_text(argv[1], "clear")) {
            bt_found_forget();
            return CMD_OK;
        }
        n = bt_found_count(&dropped);
        if (bt.scanning)
            say("searching (02 %02x): %d found so far\n", bt.scanning - 1, n);
        else if (bt.scans)
            say("last search: %s (%d); %d found, %d more not kept\n",
                bt.scan_end >= 0 ? "the module ended it, 03" : bt.scan_end == BT_SCAN_STOPPED ? "stopped" :
                bt.scan_end == BT_SCAN_NO_ROOM ? "no memory for the list" : "our time ran out", bt.scan_end, n, dropped);
        else
            say("no search yet: bt scan [SECONDS] [0|1|all]\n");
        for (int i = 0; i < n; i++) {
            struct bt_found f;
            char a[18];

            if (!bt_found_get(i, &f))
                break;
            bt_addr_text(a, sizeof a, f.addr, 1);       /* masked: the console may be logged */
            say("%2d  %s  class %02x %02x %02x %-8s  search %s  \"%s\"\n", i + 1, a, f.cls[0], f.cls[1],
                f.cls[2], bt_kind_name(bt_kind_of(f.cls)), f.modes == 3 ? "0+1" : f.modes == 2 ? "1" : "0", f.name);
        }
        if (n)
            say("(no signal strength: the module does not give one)\n");
        if (bt.pairing)
            say("pairing%s\n", bt.asking ? "" : ": waiting for the module");
        else if (bt.pairs)
            say("last pairing: %s %d (%02x)\n", bt.pair_end >= 0 ? "the module ended it, 05" :
                bt.pair_end == BT_PAIR_STOPPED ? "stopped" : "no answer", bt.pair_end, bt.pair_b1);
        if (bt.asking)
            say("it asks (type %d): %s%s; bt accept [PIN] or bt reject\n", bt.ask.type,
                bt.ask.type ? "confirm or type the passkey " : "a PIN", bt.ask.type ? bt.ask.digits : "");
    } else if (same_text(argv[0], "pair") && argc == 2) {
        int ok = 1, i;

        if (same_text(argv[1], "stop")) {
            bt_pair_stop();
            return CMD_OK;
        }
        i = (int)parse_number(argv[1], 10, &ok);
        if (!ok)
            return CMD_USAGE;
        if (bt_pair(i - 1) < 0)
            say("not now: Bluetooth off, a search or pairing running, or no entry %d in bt found\n", i);
    } else if ((same_text(argv[0], "accept") && argc <= 2) || (same_text(argv[0], "reject") && argc == 1)) {
        bt_pair_answer(same_text(argv[0], "accept"), argc == 2 ? argv[1] : 0);
    } else {
        return CMD_USAGE;
    }
    return CMD_OK;
}
