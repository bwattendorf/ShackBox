# cloud/ja-strings: Japanese screen text reviewed against English

Branch `cloud/ja-strings` (from `bench-1223`). Task: review
`firmware/src/ui/lang/ja.txt` against `en.txt`, list missing or stale
strings, fix the clear ones, leave anything uncertain on the list.

## Method

The firmware's own reader (`firmware/tools/lang.py`) decides which
translated lines the radio keeps and which it skips (a key the firmware
does not have, a too-long line, non-UTF-8, a control character, or printf
conversions that differ from the English's). The same rules are checked by
`tools/test_lang.py`. The review ran:

    cd firmware
    python3 tools/lang.py gen --check      # str_id.h / str_en.c in step with en.txt
    python3 tools/lang.py check src/ui/lang/ja.txt
    python3 tools/test_lang.py

and a one-off script that loaded both files through `lang.py`'s own
`load_english()` and `read()` to compare key by key.

## Result: ja.txt is complete and in step with en.txt

- English keys in `en.txt`: **2663**
- Japanese strings the radio would keep: **2663** (every key)
- **Missing keys (English shown on the radio): 0**
- Lines the radio would skip (bad key / format / length): **0**
- Keys in `ja.txt` the firmware does not have: **0**
- Arena used: 67187 of 90112 bytes (`LANG_ARENA`), well inside the limit.

So there are no missing strings and no stale strings in the sense the
tools can see: no English key lacks a Japanese line, no Japanese line is
dropped, and every line's `%` conversions match the English in order.
Git history confirms `ja.txt` is kept in step: the setup-wizard and VOX
English strings added this week got matching `ja.txt` commits
(`7516315` "setup wizard's words", `85018ec` "VOX rows"), and the two most
recent `en.txt` commits (`b800f31` online update, `7cc5fbb` setup wizard)
changed `ja.txt` in the same commit.

## Entries whose Japanese equals the English (432)

432 of the 2663 keys have a Japanese text byte-for-byte equal to the
English. 394 of those are acronyms, mode names, single symbols or numeric
labels that are written the same way in a Japanese ham UI (e.g. `MHz`,
`kHz`, `FT8`, `CW`, `RTTY`, `PSK`, `DMR`, `OFF`, `ON`, `AUTO`, `SWR`,
`REF`, `PA`, `NB`, `NR`). Those are correct to leave as English.

The remaining **38** contain real English words. They are listed below
with why each was left alone. **No guesses were made** (CLAUDE.md working
rule, and the task's "leave anything whose Japanese you are unsure of on
the list"). The project already shows a deliberate choice to keep such
terms in English even inside a translated sentence — e.g.
`MENU_WEB_PTT_NOTE` keeps "Web PTT" in a fully Japanese note — so these are
intentional-English or judgement calls, not oversights.

### Proper nouns / brand / mode names — keep English (correct)

    MENU_PSKREPORTER        PSKReporter
    RADIO_FDV / CALL_FDV_MODE  FreeDV / FreeDV %s
    BATT_KIND_APPLE         Apple
    BT_BLUETOOTH            Bluetooth
    OTHERS_OPEN705          Open705
    WSPR_MARSCHAT           MarsChat
    WL_X_IDLE               Winlink
    OLIVIA_INFO             Olivia %d/%d   %d..%d Hz   %s   Q %d

### Units, numbers and format strings — keep as-is

    SCOPE_REF_DB            REF %s%ddB
    SCOPE_DB_REF            %s/%ddB REF%s%d
    RADIO_TS_KHZ / RADIO_TS_HZ   TS %lukHz / TS %luHz
    RADIO_SPLIT_TX          TX %lu.%05lu
    VOICE_DEEMPH_AUTO75/50  AUTO 75us / AUTO 50us
    VOICE_DEEMPH_75/50      75 us / 50 us
    GPS_M                   %ld m
    REF_PPM                 %s ppm
    PIC_RAW                 raw
    DVMEM_KM                %lu km
    CALL_ID / CALL_TG       ID %lu / TG %lu
    FT8_MHZ_USB             %s: %lu.%04lu MHz USB
    WSPR_WSPR_MHZ_USB       WSPR: %lu.%04lu MHz USB
    DMM_MIN_MAX_AVG_N       MIN %s   MAX %s   AVG %s   n %lu
    WORLD_DX_1H_KM          DX 1h %lu km
    SAT_KM_KM_S             %d km   %s%d.%02d km/s
    ACARS_READ_SUB          %s UTC  %lu.%03lu MHz  %s%s
    POCSAG_READ_SUB         %s UTC  %lu.%04lu MHz  %s
    HOTSPOT_WEB_HTTP_HOTSPOT  Web: http://%lu.%lu.%lu.%lu/hotspot
    WLGW_70CM               70cm

### Left on the list — a Japanese wording is possible but uncertain

These could be given a Japanese label, but the right convention (katakana
loanword vs. kanji, and whether a short button is intentionally kept
English for width) is a judgement call for Bruce or a translator, so they
are left unchanged rather than guessed:

    MENU_DV_TX_MESSAGE      TX Message (D-STAR)   (cf. "Message" is メッセージ
    MENU_DV_TX_MESSAGE_2    TX MESSAGE             elsewhere, e.g. CALL_MESSAGE)
    MENU_BUSY_LOCKOUT       Busy Lockout
    MENU_WEB_PTT            Web PTT                (kept English in MENU_WEB_PTT_NOTE)
    CONN_CI_V_OFF           OFF (SET > Function > CI-V USB)   (the parenthetical
    CONN_USB_AUDIO_OFF      OFF (SET > Function > USB Audio)   is a menu path)

## Built

- Nothing in `firmware/src/ui/lang/` was changed: the review found no
  missing key, no skipped line, and no clear-cut wrong translation to fix
  without guessing. The deliverable is this list.

## Tested

    python3 tools/lang.py gen --check     -> lang: 1 checks, 0 failed
    python3 tools/lang.py check ja.txt    -> 2663 of 2663 translated, 0 skipped
    python3 tools/test_lang.py            -> 64 checks, 0 failed

## Not done / left for Bruce or a translator

- The 6 "uncertain" entries above, if a Japanese label is wanted.
- A semantic review of the 2663 existing Japanese translations (whether
  each reads well on the radio) is beyond what the tools can check and was
  not attempted; this review only confirms coverage, format and that no
  line is dropped.
