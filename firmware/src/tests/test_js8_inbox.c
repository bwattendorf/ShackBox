/* The JS8 inbox/relay firmware glue (app/js8_inbox.c), over shackbox-modes'
 * real sbx_js8_inbox_* (crates/js8 inbox.rs): a note stored and read back,
 * the card buffer round trip, a query that queues deliveries, the relay
 * switch OFF by default (a relay noted but not queued) and ON (queued),
 * and the pending send queue marking a delivered note. It links no
 * transmit code: js8_inbox.c references no radio_tx_ask / gen_tx (a key-up
 * from it is impossible by construction). Made-up Q-prefix calls only. */
#include <stdio.h>
#include "host.h"
#include "../app/js8_inbox.c"

static void stores_a_note_for_a_third_station(void)
{
    struct sbx_js8_note n;

    CHECK_EQ(js8_inbox_init(), 0);
    CHECK(js8_inbox_ok());
    CHECK_EQ(js8_inbox_count(), 0);
    CHECK_EQ(js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB MSG TO: Q3CCC MEET AT NOON", 42),
             SBX_JS8_INBOX_STORED);
    CHECK_EQ(js8_inbox_count(), 1);
    CHECK(js8_inbox_dirty());
    CHECK_EQ(js8_inbox_note(0, &n), 0);
    CHECK_STR(n.to, "Q3CCC");
    CHECK_STR(n.from, "Q1AAA");
    CHECK_STR(n.body, "MEET AT NOON");
    CHECK_EQ((int)n.utc_s, 42);
}

static void not_for_us_is_ignored(void)
{
    CHECK_EQ(js8_inbox_init(), 0);
    CHECK_EQ(js8_inbox_feed("Q2BBB", "Q1AAA: Q9ZZZ MSG NOT OURS", 1), SBX_JS8_INBOX_IGNORE);
    CHECK_EQ(js8_inbox_count(), 0);
}

static void card_buffer_round_trip(void)
{
    uint8_t buf[8192];
    uint32_t n;
    struct sbx_js8_note note;

    CHECK_EQ(js8_inbox_init(), 0);
    js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB MSG FIRST", 10);
    js8_inbox_feed("Q2BBB", "Q4DDD: Q2BBB MSG TO: Q3CCC SECOND", 20);
    n = js8_inbox_save_len();
    CHECK(n > 0);
    CHECK_EQ(js8_inbox_save(buf, sizeof buf), n);

    CHECK_EQ(js8_inbox_init(), 0);
    js8_inbox_load(buf, n);
    CHECK_EQ(js8_inbox_count(), 2);
    CHECK_EQ(js8_inbox_dirty(), 0);        /* load clears dirty */
    CHECK_EQ(js8_inbox_note(1, &note), 0);
    CHECK_STR(note.body, "SECOND");
}

static void relay_is_off_by_default(void)
{
    char line[160];

    CHECK_EQ(js8_inbox_init(), 0);
    CHECK_EQ(js8_inbox_relay(), 0);        /* OFF at every start */
    /* A relay directed at us is recognised but NOT queued while off. */
    CHECK_EQ(js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB> Q3CCC PASS IT ON", 5), SBX_JS8_INBOX_RELAY);
    CHECK_EQ(js8_inbox_pending_count(), 0);
    CHECK_EQ(js8_inbox_pending(line, sizeof line), 0);

    /* Turned on, the relay text is queued for the operator to send. */
    js8_inbox_set_relay(1);
    CHECK_EQ(js8_inbox_relay(), 1);
    CHECK_EQ(js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB> Q4DDD AND THIS", 6), SBX_JS8_INBOX_RELAY);
    CHECK_EQ(js8_inbox_pending_count(), 1);
    CHECK(js8_inbox_pending(line, sizeof line) > 0);
    CHECK_STR(line, "Q4DDD AND THIS");
    js8_inbox_pending_done();
    CHECK_EQ(js8_inbox_pending_count(), 0);
}

static void a_query_queues_the_stations_deliveries(void)
{
    char line[160];
    struct sbx_js8_note n;

    CHECK_EQ(js8_inbox_init(), 0);
    js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB MSG TO: Q3CCC WELCOME BACK", 10);
    /* Q3CCC asks whether we hold anything. */
    CHECK_EQ(js8_inbox_feed("Q2BBB", "Q3CCC: Q2BBB QUERY MSGS?", 20), SBX_JS8_INBOX_QUERY);
    CHECK_EQ(js8_inbox_pending_count(), 1);
    CHECK(js8_inbox_pending(line, sizeof line) > 0);
    CHECK_STR(line, "Q3CCC MSG WELCOME BACK");
    /* Sending it marks the note delivered. */
    js8_inbox_pending_done();
    CHECK_EQ(js8_inbox_note(0, &n), 0);
    CHECK_EQ(n.flags & 1, 1);
    CHECK(js8_inbox_dirty());
}

/* a note removed while another's delivery waits: the one sent is marked,
 * not the one now under its old number */
static void sent_after_a_removal_marks_the_right_note(void)
{
    struct sbx_js8_note n;

    CHECK_EQ(js8_inbox_init(), 0);
    js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB MSG TO: Q5EEE FIRST", 1);
    js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB MSG TO: Q3CCC SECOND", 2);
    js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB MSG TO: Q6FFF THIRD", 3);
    js8_inbox_feed("Q2BBB", "Q3CCC: Q2BBB QUERY MSGS?", 4);
    CHECK_EQ(js8_inbox_pending_count(), 1);
    js8_inbox_remove(0);
    js8_inbox_pending_done();
    CHECK_EQ(js8_inbox_note(0, &n), 0);
    CHECK_STR(n.body, "SECOND");
    CHECK_EQ(n.flags & 1, 1);
    CHECK_EQ(js8_inbox_note(1, &n), 0);
    CHECK_STR(n.body, "THIRD");
    CHECK_EQ(n.flags & 1, 0);
}

/* the same words left by two stations: two notes, one text to send. Each
 * sending marks one of them, never the one marked before again */
static void the_same_words_twice_marks_both(void)
{
    struct sbx_js8_note n;

    CHECK_EQ(js8_inbox_init(), 0);
    js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB MSG TO: Q3CCC HELLO", 1);
    js8_inbox_feed("Q2BBB", "Q4DDD: Q2BBB MSG TO: Q3CCC HELLO", 2);
    js8_inbox_feed("Q2BBB", "Q3CCC: Q2BBB QUERY MSGS?", 3);
    CHECK_EQ(js8_inbox_pending_count(), 2);
    js8_inbox_pending_done();
    CHECK_EQ(js8_inbox_note(1, &n), 0);
    CHECK_EQ(n.flags & 1, 0);
    js8_inbox_pending_done();
    for (int i = 0; i < 2; i++) {
        CHECK_EQ(js8_inbox_note(i, &n), 0);
        CHECK_EQ(n.flags & 1, 1);
    }
}

static void the_pages_view(void)
{
    static struct js8_box b;
    uint32_t s;

    CHECK_EQ(js8_inbox_init(), 0);
    js8_box_serve();
    CHECK_EQ(js8_box_get(&b), 0);
    CHECK_EQ(b.n, 0);
    js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB MSG TO: Q3CCC ONE", 1);
    js8_inbox_feed("Q2BBB", "Q1AAA: Q2BBB MSG TO: Q4DDD TWO", 2);
    js8_inbox_feed("Q2BBB", "Q3CCC: Q2BBB QUERY MSGS?", 3);
    s = js8_box_seq();
    js8_box_serve();
    CHECK(js8_box_seq() != s);
    s = js8_box_seq();
    CHECK_EQ(s & 1, 0);
    js8_box_serve();
    CHECK_EQ(js8_box_seq(), s);         /* nothing new: not written */
    CHECK_EQ(js8_box_get(&b), 0);
    CHECK_EQ(b.n, 2);
    CHECK_EQ(b.waiting, 1);
    CHECK_STR(b.front, "Q3CCC MSG ONE");
    CHECK_STR(b.note[0].text, "Q4DDD MSG TWO");         /* the newest first */
    CHECK_STR(b.note[0].from, "Q1AAA");

    CHECK_EQ(js8_box_ask(JS8_BOX_SENT, b.front), 0);
    CHECK_EQ(js8_box_ask(JS8_BOX_RELAY, 0), -1);        /* one at a time */
    js8_box_serve();
    CHECK_EQ(js8_box_get(&b), 0);
    CHECK_EQ(b.waiting, 0);
    CHECK_EQ(b.note[1].sent, 1);
    CHECK_EQ(b.note[0].sent, 0);

    CHECK_EQ(js8_box_ask(JS8_BOX_SENT, "Q4DDD MSG TWO"), 0);    /* picked in the list */
    js8_box_serve();
    CHECK_EQ(js8_box_ask(JS8_BOX_RELAY, 0), 0);
    js8_box_serve();
    CHECK_EQ(js8_box_ask(JS8_BOX_DELETE, "Q3CCC MSG ONE"), 0);
    js8_box_serve();
    CHECK_EQ(js8_box_get(&b), 0);
    CHECK_EQ(b.relay, 1);
    CHECK_EQ(b.n, 1);
    CHECK_STR(b.note[0].text, "Q4DDD MSG TWO");
    CHECK_EQ(b.note[0].sent, 1);

    js8_inbox_feed("Q2BBB", "Q4DDD: Q2BBB QUERY MSGS?", 5);
    CHECK_EQ(js8_box_ask(JS8_BOX_DROP, "Q4DDD MSG TWO"), 0);
    js8_box_serve();
    CHECK_EQ(js8_box_get(&b), 0);
    CHECK_EQ(b.waiting, 0);
    CHECK_EQ(b.n, 1);                   /* off the queue, still kept */
}

int main(void)
{
    stores_a_note_for_a_third_station();
    not_for_us_is_ignored();
    card_buffer_round_trip();
    relay_is_off_by_default();
    a_query_queues_the_stations_deliveries();
    sent_after_a_removal_marks_the_right_note();
    the_same_words_twice_marks_both();
    the_pages_view();
    return check_done("test_js8_inbox");
}
