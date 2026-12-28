# AllStarLink: node numbers, the registration server, and third-party software

This note records what AllStarLink's public pages say about registering a
node, node numbers and the registration server, so ShackBox's AllStar node
work (`crates/iax2`) stays inside their rules. It is a plain reading of
public pages on the dates below, **not legal advice and not a licence to
connect**. Bruce reads the current terms and decides before any ShackBox
build connects to a real AllStarLink server. Nothing in `crates/iax2`
connects to anything: it only turns datagrams into fields and back.

Pages read (2026-12-24):

- Portal basics: <https://allstarlink.github.io/basics/portal>
- Getting started: <https://allstarlink.github.io/user-guide/gettingstarted>
- Sign up: <https://allstarlink.org/portal/register.php>
- External applications: <https://allstarlink.github.io/user-guide/externalapps>
- Node-number policy changes (Feb 2026):
  <https://community.allstarlink.org/t/allstarlink-node-number-policy-changes/24198>

## Account and node numbers

- You register on the AllStarLink **Portal** at allstarlink.org, which "is
  where you manage the administration for all the servers and nodes you
  create to link to the network." Registration asks you to **create an
  account and upload a copy of your amateur licence**, and to validate your
  e-mail: "Be sure to click the link in the email to validate your address,
  or your account request will not proceed."
- "Your first node number is automatically approved." Further nodes can be
  made from your primary number with the NXX extension (up to ten, e.g.
  63001 → 630010 and 630011–630019). "If you need a completely different
  additional node number, additional node requests are subject to admin
  approval."
- Node-number policy changed in 2026 (announced Feb 2026, effective April
  2026): unused five-digit numbers are reclaimed after ~24 months
  ("reclaiming five-digit node numbers that have not been used in at least
  24 months"), and new numbers are assigned at random, not sequentially:
  "Node numbers will be assigned randomly from any available number between
  20000 to 29999 and 40000 and 69999." Numbers starting with `3` still mean
  EchoLink.
- Each node has a **node password** set in the Portal; the node software
  needs it to register with the AllStarLink servers.

## The registration server and the link

- The network reaches a node over **IAX2 on UDP port 4569** (RFC 5456's
  standard port): the Portal's IAX Port setting "is a critical setting ...
  the UDP port the network uses to connect to your server. In many cases,
  the default of `4569` (the standard IAX port) is fine." Several servers
  behind one NAT use different ports.
- A node **registers** (IAX2 `REGREQ`/`REGAUTH`/`REGACK`, MD5 challenge)
  with the AllStarLink registration server using its node number as the
  username and its Portal node password; that is what `crates/iax2`'s
  registration state machine speaks. ShackBox would send only the node's
  own number and the MD5 response (never the password in the clear).

## Third-party node software

- The pages read **do not state a formal "terms of use" or an explicit
  policy on third-party or AI-written node software.** They do list
  third-party *client* apps that connect to a node (RepeaterPhone,
  Transceive, DVSwitch Mobile, SharkRF M1KE) through the node's Web
  Transceiver setting, so connecting from software other than the stock
  ASL3 is clearly contemplated — but that is not the same as a written
  permission to register an independent node implementation.
- AllStarLink's own node software (Asterisk, `app_rpt`, the ASL3 packages)
  is **GPL**. ShackBox does **not** read or copy any of it; `crates/iax2`
  is written only from RFC 5456, ITU-T G.711 and AllStarLink's public
  documentation.

## AllStarLink's answer (2026-12-27)

Bruce reported on 2026-12-27 that AllStarLink answered his question: ShackBox
is allowed **as long as it follows
<https://allstarlink.org/terms/#intellectual-property>**. This is Bruce's
report of the answer; its own words are not copied here.

The terms (effective 2026-12-13, read 2026-12-27), in short:

- "AllStarLink", "AllStar", "Allstar" and the logo are trademarks. The names
  may be used to refer to the network accurately, never so that it suggests
  endorsement or affiliation. ShackBox does not use the logo.
- Section 2 names systems that let third-party applications reach the network
  among the services; section 4: respect every node owner's access
  restrictions, through third-party applications too, and never bypass them.

The page and the manual carry: "AllStarLink and AllStar are trademarks of
AllStarLink, Inc. ShackBox is not affiliated with or endorsed by it."

## What must still happen before ShackBox connects (Bruce decides)

1. DONE 2026-12-27: the terms read and AllStarLink's answer received (above).
2. Use only the operator's **own** node number and Portal password, entered
   on the radio, masked, never logged.
3. Keep to the standard IAX2 behaviour (UDP 4569, the registration refresh
   the Portal sets) and do not poll or retry faster than a normal node.
4. Only then, and only with Bruce present, point a ShackBox build at a real
   AllStarLink server. Until that day, `crates/iax2` is tested only against
   our own endpoints in memory.
