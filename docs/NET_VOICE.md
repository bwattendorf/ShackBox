# NET VOICE

**MENU > DV > NET VOICE** (`app/net_voice_ui.c`, core
`app/net_voice.c`): one easy place on the radio to pick a voice network and
a room, listen, and see who is talking. It is a front door over ShackBox's
own engines; it adds no network of its own.

It was asked for by an operator who likes the "QSO One" app's single, simple
front door for voice networks. NET VOICE is ShackBox's own design, name,
icon, screen and code: nothing of that app is copied, and it connects to no
network of its own. Only its public pages were read, to understand what
people like about a one-screen chooser.

## What it is, and is not

- It is a **page**, not a second network engine. Linking and listening are
  the hotspot's (`app/hotspot.c`): the radio plays what the reflector sends.
  It is the hotspot's one link, so with its RF TX on (SETUP's, or LIVE's START
  while LINK stays on) a room touched here goes on the air too, with no
  question asked; the help line then reads "RF TX ON: network calls go on the
  air". Every call is checked as always (`hs_air.c`). Talking is Network
  Terminal's (`app/nt.c`), with its own lock.
- **Nothing here keys the radio.** The page never calls `gen_tx` or
  `radio_tx_ask`; `test_tx_paths` stays as strict. TALK only shows Network
  how to talk (DV GW, TERM on, Transmit ON, PTT).

## The networks

Eight tiles (`enum nv_net`): D-STAR (DExtra), DMR, YSF, M17 — carried by the
hotspot today — then P25, NXDN, AllStar and EchoLink. Each tile's readiness
(`nv_ready_of`; AllStar and EchoLink have a page, a login and an engine of
their own, `app/as_ui.c` and `app/el_ui.c`, and share nothing with the rest) is one of: ready; needs Wi-Fi; needs your callsign; needs
your DMR ID (DMR only); or not built yet. A ready tile is bright; one that
needs something shows the short reason; a not-built tile is dimmed and a
touch says "not built yet".

Which networks a build can link is a capability bitfield (`struct nv_caps`,
default `NV_BUILT_HOTSPOT`). P25 and NXDN link like the others but
show a call's IDs only, no sound (`nv_net_has_sound`).

## Rooms

- **FAVORITES**: the operator's own card file `\SHACKBOX\CONFIG\NETVOICE.TXT`
  (`SDF_NETVOICE`, read and written whole with `cfg_file`), one line per
  room: `NET;LABEL;HOST;ROOM`. A blank line or one starting with `#` is a
  comment; any other line that does not parse is skipped and counted
  (`nv_favs`), never a crash. **Save room** adds the linked room.
- **RECENT**: the last rooms linked, newest first, kept in RAM
  (`nv_recent`).
- **Code plug destinations**: NET VOICE shows favorites and recent for the
  chosen network. The code plug's destinations-by-network are not browsed
  in this page yet (see "Not done").

Touching a room links to it (`link_dest`): it sets the hotspot's network
(`settings.hsx_net`), the host (`hotspot_set_host`), the DExtra reflector
(`hotspot_set_ref`) or the DMR talk group (`settings.hsx_tg`), records the
room in RECENT, and starts the hotspot link, as
DV GW's LINK does. Module and DG-ID detail still follow **DV GW > SETUP**.

## Who is talking

The status line shows *Not linked*, *linked*, *Listening* or *Talking* with
the room, from `hotspot_status` and `nt_status`. The last call heard is
shown; a touch opens that station's info page through the shared lookup
(`stn_open_call`, issue #130) — NET VOICE writes no lookup of its own.

## Files

- `app/net_voice.c` / `.h` — the pure core (no screen, radio, socket or
  card): the network catalogue and readiness, the favorites parser/writer,
  the recent list. `tests/test_net_voice.c`.
- `app/net_voice_ui.c` / `.h` — the LVGL page over the core, the hotspot,
  Network Terminal and the card file.
- `\SHACKBOX\CONFIG\NETVOICE.TXT` — the favorites file (`SDF_NETVOICE`).

## Not done

- **Code plug destinations in the page.** The code plug has destinations
  (`sbx_cp_dest`), but `cp_list` has no "destinations for network X" reader
  shaped for the GUI, and `cp_*` is being changed elsewhere. Browse the
  full destinations in **CODE PLUG** / **DV GW SETUP** for now; wiring a
  by-network destination list into NET VOICE waits on a small `cp_list`
  addition from the code-plug owner.
- **Setting a specific DExtra module / YSF DG-ID from a room.** There is no
  public hotspot setter for the module, so that stays in DV GW SETUP.
- **On-radio behaviour.** The link/listen path reuses the hotspot, which is
  itself PC-tested only; NET VOICE has not been linked from a radio.
