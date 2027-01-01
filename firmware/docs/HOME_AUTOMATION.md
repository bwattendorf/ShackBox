# DTMF home automation (MENU > TOOLS > HOME)

You key DTMF digits on your handheld. The IC-705 hears them on its
receiver, decodes them and looks the code up in `\SHACKBOX\CONFIG\HOME.CSV` on the
SD card. It then tells your home-automation system over Wi-Fi what to do,
for example to turn on a light.

Two kinds of action cover most systems:

- **HTTP**: a `GET` or `POST` to a URL on your home network. This covers
  Home Assistant webhooks, Node-RED's `http in` node, Hubitat's Maker API,
  and Shelly and Tasmota devices directly.
- **MQTT**: a PUBLISH to a broker. This covers Home Assistant's MQTT
  integration, openHAB's MQTT binding, Node-RED, Zigbee2MQTT and Tasmota.

## Read this first: DTMF is not secure

**DTMF goes over the air in the clear.** Anyone listening on the frequency
can write your digits down, PIN included, and send them again later.
The PIN and the lockout only stop people from guessing. They do nothing
against someone who heard you once.

**Do not use this for anything that must stay safe:** door locks, garage
doors, gates, alarm systems, heating that could cause damage, or anything
where a stranger's replay would hurt. Lights, a fan or a "radio is on the
air" lamp are fine.

The radio only receives for this feature: Open705 never transmits, and
it sends no reply or acknowledgement on the air. Your own handheld sends
the digits, in the clear, and you identify as your licence requires.

A note on the rules (not legal advice): in the US, Part 97 forbids
messages encoded to obscure their meaning (97.113(a)(4)) and has other
limits on what amateur stations may carry. DTMF control tones sent in the
clear with your identification are widely used, for example to control
repeaters, but the rules are yours to check, for your country and band.

## What you need

1. **Wi-Fi on and joined** (SET > WLAN Set, or `WIFI.TXT`). The radio must reach
   the device or server on your LAN.
2. **The squelch open on your signal.** The decoder hears what goes to the
   speaker (before the volume knob). FM is the usual mode.
3. **`\SHACKBOX\CONFIG\HOME.CSV` on the card**, with a `#pin` line (see below)
   (on a card from before, `\IC-705\HOME.CSV`: the radio moves it there once, at the first start, and leaves the old one as `HOME.OLD`; `docs/SD_LAYOUT.md`).
4. **MENU > TOOLS > HOME**, then **ON**. ON is not kept: after a restart
   the feature is OFF until you turn it on again.

Then key `*`, the PIN, the code and `#` on the handheld, for example
`* 4 7 1 1 1 1 #` for PIN 4711 and code 11. Hold each key for a moment
(about 50 ms or more) and leave a short gap between keys. Five seconds
without a digit drops an entry that has not ended.

## The page

| Item | What it does |
|---|---|
| state line | OFF; ON listening; ON but not on `#freq`; ON LOCKED with the time left |
| Heard | the last digits heard. The PIN's digits show as `x`. |
| third line | the last action and its result, or what is wrong with HOME.CSV |
| code tiles | the codes' names. Touch one to pick it for TEST. |
| three small lines | the last attempts, newest first, with the time since power-on |
| **ON/OFF** | listen, or stop. The audio feed and the decoder run only while ON. |
| **TEST** | send the picked code's action now, without DTMF, to check the network side at the bench. TEST works while OFF too. |
| **RELOAD** | read HOME.CSV again after you change it |
| return | back to where it was opened from. Listening goes on with the page closed. |

Results: `HTTP 200 OK` (any 2xx is OK), `HTTP 404` and so on,
`MQTT published` (the broker accepted the connection; at QoS 0 nothing
confirms the message itself), `MQTT bad user name or password`,
`Wi-Fi off`, `Wi-Fi not connected`, `name not found`,
`connection refused`, `timed out`, `no HTTP answer`.

Every attempt also goes to the log (the `home` tag): wrong PINs, locked
refusals, unknown codes, actions and their results. The log never holds
the PIN, the broker's password or a URL's path, because a webhook id or an
access token is usually in the path. It shows `http://HOST:PORT/...`.

## HOME.CSV

A text file in `\IC-705\` on the card, at most 6144 bytes, with up to 16
codes. Lines starting with `#` followed directly by a keyword and a comma
are settings. Other `#` lines, blank lines and the header line
`code,name,...` are ignored.

### Settings

| Line | Meaning |
|---|---|
| `#pin,4711` | the PIN: 4 to 8 of `0-9 A-D`. **Required**: without it every code is refused. |
| `#lockout,3,15` | after 3 wrong PINs in a row, refuse everything for 15 minutes (the default). A right PIN resets the count. A restart clears a lockout. |
| `#freq,145.525` | only listen on this frequency (MHz, within 1 kHz). Leave the line out to listen on any frequency. |
| `#mqtt,192.168.1.10,1883,USER,PASSWORD` | the MQTT broker. The port is 1883 if left empty. USER and PASSWORD can be left out. The password may contain commas. |
| `#client,open705` | the MQTT client id (default `open705-home`, at most 23 characters) |

### Codes

```
code,name,type,target,payload
```

- **code**: 1 to 8 of `0-9 A-D`: what you key after the PIN. Not `*` or
  `#`. Each code may appear once.
- **name**: what the page shows, at most 15 characters.
- **type**: `GET`, `POST` or `MQTT`.
- **target**: for GET and POST, an `http://` URL. For MQTT, the topic
  (no `+` or `#`).
- **payload**: for POST, the body. It is sent as `application/json` when
  it starts with `{` or `[`, and as `text/plain` otherwise. For MQTT, the
  message. For GET, leave it empty. The payload runs to the end of the
  line, commas included. The other fields cannot contain commas: write
  `%2C` in a URL.

Lines that are not right are skipped. The page shows how many lines were
skipped and the first one's number.

**HTTP only, no HTTPS.** There is no TLS on the radio, so use plain
`http://` to devices on your own network. Do not send anything over the
internet this way. Use IP addresses: names are looked up with the DNS
server from DHCP, and `.local` (mDNS) names are not resolved.

## Examples

All addresses below are examples on a private network. Use your own.
`WEBHOOK_ID`, `TOKEN`, `APP_ID`, `DEVICE_ID`, `USER` and `PASSWORD` are
placeholders.

### Home Assistant, webhook

In Home Assistant, make an automation that is triggered by a webhook:

```yaml
alias: Porch light from the radio
triggers:
  - trigger: webhook
    webhook_id: WEBHOOK_ID          # a long random string: it is the password
    allowed_methods: [POST]
    local_only: true
actions:
  - action: light.toggle
    target:
      entity_id: light.porch
```

HOME.CSV:

```
#pin,4711
code,name,type,target,payload
11,Porch light,POST,http://192.168.1.10:8123/api/webhook/WEBHOOK_ID,{"from":"radio"}
```

The webhook answers `HTTP 200` even when the automation does nothing, so
check the automation's trace in Home Assistant when you test.

### Home Assistant, MQTT

You need a broker, for example the Mosquitto add-on, with a user for the
radio. Add an automation with an MQTT trigger:

```yaml
alias: Fan from the radio
triggers:
  - trigger: mqtt
    topic: radio/fan
actions:
  - action: fan.turn_on
    target:
      entity_id: fan.shack
```

HOME.CSV:

```
#pin,4711
#mqtt,192.168.1.10,1883,USER,PASSWORD
code,name,type,target,payload
21,Shack fan,MQTT,radio/fan,ON
```

### A Shelly plug or relay

Shelly devices take plain HTTP on the LAN. Turn off "restrict login" on
the device or the request will be refused, because there is no place for
a password here.

```
#pin,4711
code,name,type,target,payload
31,Plug on,GET,http://192.168.1.31/relay/0?turn=on,
32,Plug off,GET,http://192.168.1.31/relay/0?turn=off,
33,Plus on,GET,http://192.168.1.32/rpc/Switch.Set?id=0&on=true,
34,Plus off,GET,http://192.168.1.32/rpc/Switch.Set?id=0&on=false,
```

`/relay/0` is the first-generation API. `/rpc/Switch.Set` is the API of
the Plus and Pro devices.

### Tasmota

Over HTTP (with no web password set on the device):

```
41,Lamp on,GET,http://192.168.1.41/cm?cmnd=Power%20On,
42,Lamp off,GET,http://192.168.1.41/cm?cmnd=Power%20Off,
```

Or over MQTT, if the device is connected to your broker (its topic is set
in Tasmota's MQTT settings):

```
#mqtt,192.168.1.10,1883,USER,PASSWORD
43,Lamp on,MQTT,cmnd/lamp/POWER,ON
44,Lamp off,MQTT,cmnd/lamp/POWER,OFF
```

### Others

- **Node-RED**: an `http in` node (method POST, URL `/radio`) feeding your
  flow, and an `http response` node:
  `51,Node-RED,POST,http://192.168.1.10:1880/radio,{"code":51}`. Or an
  `mqtt in` node on a topic you publish to.
- **Hubitat** Maker API (local URL):
  `61,Hall on,GET,http://192.168.1.12/apps/api/APP_ID/devices/DEVICE_ID/on?access_token=TOKEN,`
- **openHAB**: its REST API wants an API token in a header, which this
  cannot send. Use the MQTT binding with a broker instead.
- **Zigbee2MQTT**: publish to `zigbee2mqtt/FRIENDLY_NAME/set` with
  `{"state":"ON"}`.

## Limits

- One action at a time. A code heard while one is still being sent is
  refused (`busy, not sent`).
- Plain HTTP and MQTT only. No TLS, no HTTP authentication headers, no
  MQTT QoS 1 or 2 and no retained messages.
- Each action has 8 seconds to connect, send and get its answer.
- The decoder finds tones within about 1 % of the DTMF frequencies. It
  refuses a pair with more than 8 dB of twist (or 6 dB the other way),
  tones under about -50 dBFS, and sound with much besides the two tones
  (speech, noise, music). Tones need about 40 ms, and gaps about 40 ms
  (less if the gap is silent).
- The lockout and the history are kept in RAM only. A restart clears them.
