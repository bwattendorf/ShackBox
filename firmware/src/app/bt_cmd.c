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
 *   bt connect              the paired list, numbered; the connects' state
 *   bt connect N [P] [A]    "07 P addr A" to the Nth paired (P 0..4, 1;
 *   bt connect found N ..   A 1 or 3, 1): research; the headset waits, every
 *                           frame logged, till "bt disconnect N" or bt off
 *   bt disconnect N         "08 00 pp addr" to the Nth paired
 *
 * Every address printed masked to its last 2 bytes, as in the log: the
 * console's text may be kept. */
#include <stdint.h>
#include "bt.h"
#include "bt_frames.h"
#include "remote.h"

/* "bt connect": the paired list as the module gave it (0C), and what the
 * console's connects did */
static void say_paired(void)
{
    for (int i = 0; i < bt.paired && i < BT_DEVS; i++) {
        const struct bt_dev *d = &bt.dev[i];
        char a[18];

        bt_addr_text(a, sizeof a, d->addr, 1);
        say("%2d  %s  kind %02x  class %02x %02x %02x  %8s  \"%s\"\n", i + 1, a, d->kind, d->cls[0],
            d->cls[1], d->cls[2], bt_kind_name(bt_kind_of(d->cls)), d->name);
    }
    if (!bt.paired)
        say("nothing paired (or Bluetooth not on)\n");
    say("console connects %d, last 07 answer %d%s; connected %d; frames new to us %d, 82 (data) %d\n",
        bt.conns, bt.conn_answer, bt.held ? "; held: the headset waits, every frame logged" : "",
        bt.connected, bt.unknown, bt.data_frames);
}

/* "bt connect [found] N [P] [A]", "bt disconnect N" */
static int connect_cmd(int argc, char **argv)
{
    int dis = same_text(argv[0], "disconnect"), from_found = 0, ok = 1, i, p = 1, a = 1;
    struct bt_found f;
    const uint8_t *addr;
    int kind;

    if (!dis && argc == 1) {
        say_paired();
        return CMD_OK;
    }
    if (!dis && argc >= 2 && same_text(argv[1], "found"))
        from_found = 1;
    if (argc < 2 + from_found || argc > (dis ? 2 : 4 + from_found))
        return CMD_USAGE;
    i = (int)parse_number(argv[1 + from_found], 10, &ok) - 1;
    if (argc >= 3 + from_found)
        p = (int)parse_number(argv[2 + from_found], 10, &ok);
    if (argc >= 4 + from_found)
        a = (int)parse_number(argv[3 + from_found], 10, &ok);
    if (!ok || p < 0 || p > 4 || a < 0 || a > 255)
        return CMD_USAGE;
    if (from_found) {
        if (!bt_found_get(i, &f)) {
            say("no entry %d in bt found\n", i + 1);
            return CMD_OK;
        }
        addr = f.addr;
        kind = 0;
    } else {
        if (i < 0 || i >= bt.paired || i >= BT_DEVS) {
            say("no entry %d in the paired list (bt connect: the list)\n", i + 1);
            return CMD_OK;
        }
        addr = bt.dev[i].addr;
        kind = bt.dev[i].kind;
    }
    if ((dis ? bt_disconnect_from(addr, kind) : bt_connect_to(addr, p, a)) < 0)
        say("not now: Bluetooth off, or a search, pairing or connect running\n");
    else
        say(dis ? "sent 08; the answer in the log (log)\n"
                : "sent 07 %02x addr %02x; the answer and every frame in the log (log); bt disconnect %d undoes it\n",
            p, a, i + 1);
    return CMD_OK;
}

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
            char s[100];

            if (!bt_found_get(i, &f))
                break;
            bt_found_text(s, sizeof s, i + 1, &f);      /* address masked: the console may be logged */
            say("%s\n", s);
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
    } else if (same_text(argv[0], "connect") || same_text(argv[0], "disconnect")) {
        return connect_cmd(argc, argv);
    } else if ((same_text(argv[0], "accept") && argc <= 2) || (same_text(argv[0], "reject") && argc == 1)) {
        bt_pair_answer(same_text(argv[0], "accept"), argc == 2 ? argv[1] : 0);
    } else {
        return CMD_USAGE;
    }
    return CMD_OK;
}
