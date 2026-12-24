# cloud/allstar-terms (2026-12-24)

Research only, no code, nothing connects to any server. For the Ideas item
**AllStar Link node** (Bruce, 2026-12-23): ShackBox as an AllStar node over
Wi-Fi. That item already says: "Before any code connects to AllStarLink's
servers: read their terms for third-party node software and tell Bruce."
This doc is that reading.

A sibling branch `cloud/allstar-iax2` covers the IAX2 wire protocol (RFC
5456) and G.711. This branch covers only the **terms, eligibility,
registration, node-number and password issuance, and keep-alive rules**
from AllStarLink's public documents. The shared file `docs/ALLSTAR_TERMS.md`
was **left uncreated on purpose** to avoid a merge conflict with the IAX2
branch; all of this branch's research is in this status doc.

No GPL/LGPL/AGPL source was read: Asterisk, `app_rpt` and the ASL3 node
software are GPL and were **not** opened. Only AllStarLink's public
documentation sites, the portal pages, and the AllStarLink **Standards**
repository (licensed **CC-BY-4.0**, documents not code) were read, as
documentation, on **2026-12-24**. Everything marked **assessment** is this
session's reading of the facts, not a quote.

---

## Sources

| Document | What it is | Terms / licence | Read |
|---|---|---|---|
| allstarlink.org/portal/register.php — "Sign Up for AllStarLink" | Sign-up page | Site content | 2026-12-24 |
| allstarlink.github.io/basics/portal | Portal user guide: account, node numbers, passwords | Site content | 2026-12-24 |
| allstarlink.github.io/user-guide/gettingstarted | Getting started | Site content | 2026-12-24 |
| allstarlink.github.io/user-guide/externalapps | External apps, auth methods, node registration | Site content | 2026-12-24 |
| allstarlink.github.io/developers/api | Developer API: directories, rate limits, auth APIs | Site content | 2026-12-24 |
| github.com/AllStarLink/Standards (README + LICENSE) | Standards index | **CC-BY-4.0** | 2026-12-24 |
| ASL002-App_Authentication.md (raw) | AppAuth spec (Accepted) | CC-BY-4.0 | 2026-12-24 |
| ASL003-AI_Use_Practice.md (raw) | AI-use practice (Active, 2026-09-24) | CC-BY-4.0 | 2026-12-24 |

Not read: any Asterisk/`app_rpt`/ASL3 source; the Simple-Node-Auth and
WebTransceiver server code; ASL004 (draft, node key auth) in full. No page
of community.allstarlink.org or the helpdesk KB was needed for the facts
below; the portal and developer pages carry them.

---

## Is there a Terms of Service for third-party node software?

**No standalone Terms-of-Service or Acceptable-Use document was found**
anywhere read — not on the portal, the sign-up page, Getting Started, the
developer API page, or in the Standards repo. A web search for an
AllStarLink ToS / AUP returned only unrelated sites. The only written,
enforceable rules are scattered across those pages:

1. **Eligibility (the hard rule).** The sign-up page states plainly: *"To
   use AllStarLink you must be an Amateur Radio operator with a current
   license."* Non-hams *"can still use it for other lawful purposes without
   an account."* So the network is gated on a licensed callsign, not on
   which software you run.
2. **License verification.** Registration checks your details against QRZ
   or other public databases; *"If you are not listed in any publicly
   accessible database we will ask you to email a copy of your license."*
   Email must be verified before the request is seen; callsign
   verification takes up to ~24 hours.
3. **One account per person** (email addresses must be unique).
4. **Amateur-radio etiquette** applies, and you must get the node
   operator's permission before controlling a node (Getting Started).
5. **API cache / rate limits** (below) — the only machine-enforced rules.

**Nothing read forbids a third-party or alternative node implementation.**
Every official doc *assumes* you run ASL3 ("install and run ASL3" on a PC
or Raspberry Pi), but none says the node software must be ASL3, and none
names a prohibited client. The published external-apps page in fact lists
several non-ASL third-party clients as supported (RepeaterPhone,
Transceive, DVSwitch Mobile, SharkRF M1KE, IAXRpt, Linphone), which shows
third-party software connecting is an accepted, documented practice.

**Assessment:** there is no written permission *or* prohibition for an
alternative node like ShackBox. The barrier is the licensed-ham account,
which the operator already has, not a software rule. This matches the
EchoLink-style gate, not the SOTA-style "AI software needs prior approval"
gate — see the AI note below.

---

## How node numbers are issued

(From the portal guide.)

1. Create an account at allstarlink.org, upload/verify your license, verify
   email (~24 h).
2. Portal → **Server Settings** → "Proceed with Server Setup": set server
   location, latitude and longitude, Submit.
3. Portal → **Node Settings** → "Manage node numbers" → "Get my node
   number" (with your server selected).
4. **Your first node number is automatically approved. Additional node
   numbers are subject to admin approval.**
5. An **NNX** extension adds a trailing zero to your primary number (e.g.
   63001 → 630010) and opens nine more (…11–…19). (adv-topics/nnx)

So one node is self-service for any verified ham; more than one may wait on
a human admin.

---

## How node passwords are issued

- **A random password is assigned to each node by the portal.** View it via
  "Show" in the Password column on Node Settings.
- It is used *"during the provisioning of your ASL3 installation to allow it
  to authenticate to the registration servers."* So the node password is the
  credential a registering node presents to the ASL registration system.
- The operator can change it under the node's parameters ("follow the
  guidelines shown" — the specific rules were not listed on the page).
- The IAX port defaults to **4569/UDP**; if changed in the portal the node
  software must match.

**For ShackBox:** the node number + node password are the user's own,
entered on the radio, masked, never logged — exactly as the Ideas item
already specifies. They come from the user's portal account; ShackBox never
issues or stores them centrally.

---

## Registration and keep-alive rules

(From externalapps and the developer API page.)

- **Network registration:** a node registers with the ASL registration
  system over HTTP or IAX; the server records the node's current public IP.
  Other nodes then find it by **DNS** (ASL3; new/changed info propagates to
  DNS *"within 60 seconds of registration"*) or by a **downloaded node
  list** (ASL2; updates ~every 5 minutes).
- **Keep-alive cadence:** the documented node-mode registration (DVSwitch
  Mobile Node Mode, the one published example) uses host
  **`register.allstarlink.org`, port 4569**, with the node number and node
  password, and the registration is **refreshed once per minute**. That is
  the only published keep-alive interval found.

**Assessment:** "register once a minute to register.allstarlink.org:4569
with node number + node password, then be reachable by DNS" is the whole of
the node-side registration contract that is publicly documented. ShackBox's
"network node" path (way 1) would follow exactly this.

---

## Node-directory / lookup APIs (and their explicit rate rules)

If ShackBox ever downloads the node list (ASL2-style, instead of per-node
DNS), the developer API page sets explicit limits that count as terms:

- **DNS is preferred** (adv-topics/dns-servers).
- **extnodes text directories** (5-minute cache each):
  `snodes.allstarlink.org/gennodes.php` (recommended),
  `…/diffnodes.php` (compat alias), `node1…/nodes.pl` (deprecated).
  Rule, verbatim: *"Do not retrieve these APIs more than once every
  {CACHE TIME} per listed URL."*
- **Allmon description directory** `allmondb.allstarlink.org/allmondb.php`,
  15-minute cache, same once-per-interval rule.
- **Stats API** (JSON): `…/api/stats/` 1 req/min/IP; `…/api/stats/{node}`
  30 req/min/IP total; `…/api/stats/mapData` 1 req/min/IP.
- **`asnodes.org` is NOT official** — *"not related to, maintained by, or
  supported by the AllStarLink project."* Use `nodes.allstarlink.org`.

**For ShackBox:** cache a downloaded list on the card and refresh no more
than once per the stated interval per URL — same discipline already used
for DVRef (CC BY) and the weather fetch.

---

## Authentication paths for a third-party client

The external-apps page lists four methods; the developer API page adds the
modern app path. Ranked by how clean they are for ShackBox:

1. **AppAuth (ASL002, "Accepted").** The official modern path for
   **node-less apps**. Flow: the app POSTs JSON `{username, password,
   client-id}` (the user's **portal** login) to
   `https://api.allstarlink.org/.../appauth/request`; the server returns a
   one-time **SHA-256 token**; the app puts `TOKEN/CALLSIGN` in the IAX2
   `CALLERID(name)`; the node validates it (one-time, consumed). Tokens
   expire after 86400 s. `client-id` is a per-install UUIDv4, explicitly
   *"not an authentication credential … MUST NOT be treated as a trusted …
   identity"* (rate-limiting/telemetry only). **No developer registration,
   API key, or app approval** — endpoints are *"callable unprivileged"*;
   any party with a portal account can use it. Rate limits: ≤3 live tokens
   per client-id+username; create 1/s per client-id, 10/s per IP; validate
   10/s per IP; 20 req/s/IP backstop; HTTP 429 then a ≥5-minute block on
   persistent overage. (The spec is still a Draft/Accepted doc with a
   `TODO` in the request URL — the exact path is not final.)
2. **IAX Direct / SIP Direct.** The client sends a username+password that
   must match credentials the **remote node operator** configured
   (`iax.conf`). The operator must **opt in** to allow external
   connections. No central auth; fine for connecting to your own node.
3. **WebTransceiver (WT).** **Deprecated and being retired** (transition
   ~2026-12 through 2027-12 per the dates on the developer page). Node
   operators can disable it; some clients require a paid version
   (DVSwitch). Do not build on WT.
4. **Simple Node Auth.** **Deprecated and NOT open** — access must be
   arranged with AllStarLink Infrastructure Administrators (contacts N8EI,
   WA8WCO via the community forum); they issue an `api` password. Not a
   path for an open-source client.

**Assessment:** ShackBox has two clean options, both using the user's own
credentials and needing no special approval from AllStarLink:
- **Node mode (way 1 in the Ideas item):** register as a node (node number +
  node password → `register.allstarlink.org:4569`, refresh 1/min), connect
  by IAX2. This is the alternative-node route; undocumented only in that
  all official docs assume ASL3, but not forbidden, and other non-ASL nodes
  (SharkRF M1KE's IAX2 mode) connect this way.
- **App mode (AppAuth / ASL002):** node-less, mint a one-time token from the
  user's portal login, present it over IAX2. This is the *officially
  blessed* third-party path and needs no node number at all — arguably the
  simpler first target for ShackBox's "network node" way 1.

---

## AI-written-software note (relevant to ShackBox)

ShackBox is built with Claude, and Bruce has flagged elsewhere that some
services (SOTA) require prior approval for AI-generated software. For
AllStarLink: **ASL003 "AI Use Practice" (Active, 2026-09-24, CC-BY-4.0)
applies only to contributions to AllStarLink's own projects and services**
(code, docs, issues, PRs, forum/support content). It explicitly **says
nothing about third-party software that connects to the network**, so it
does **not** restrict an AI-built client like ShackBox. Its stance on AI is
"neither required nor prohibited," with disclosure and a human taking
responsibility — only for people contributing *to ASL*. There is **no
AI-software approval gate** for a third-party node/app.

---

## Recommendation for Bruce

1. **No published term forbids ShackBox as an AllStar node or app.** The
   gate is a current amateur license + a portal account, which the user
   provides. There is no ToS to accept and no third-party-software
   approval process (unlike SOTA).
2. **But there is also no written *permission* for an alternative node
   implementation** — every official doc assumes ASL3. Recommend a short
   courtesy note to the AllStarLink admins (community forum / helpdesk)
   confirming a non-ASL3, open-source node client that registers normally
   and honours the rate limits is welcome, before any ShackBox build
   connects. This mirrors how ShackBox treats POTA/SOTA/DVRef. **This
   session contacted no one.**
3. **Prefer AppAuth (ASL002) for the first "network node" target:** it is
   the officially documented third-party path, node-less, uses the user's
   own portal login, and needs no admin approval — while ASL002 is still a
   Draft/Accepted doc with a `TODO` in its endpoint URL, so pin the final
   URL before coding.
4. **Add an AllStarLink row to `docs/SERVICES.md`** (status "Ask first":
   OFF / never connects until Bruce records the written answer and date),
   per the repo's services rule. Left for Bruce's laptop session — this
   branch does not edit `docs/SERVICES.md` to avoid clashing with the IAX2
   branch.
5. Credentials: node number, node password and portal login are the user's
   own, entered on the radio, masked, never logged — already in the Ideas
   item.

---

## Done / not done

Done: the terms / eligibility / registration / password / keep-alive /
auth-path research above, with a sources table (URLs, dates, licences),
facts quoted and assessments marked; the AI-use-policy check; a
recommendation.

Not done / open: nobody was contacted (no code connects, per the task);
the exact AppAuth endpoint URL is a `TODO` in ASL002 and must be pinned
later; ASL004 (draft node key-based auth) was not read in full; no
Asterisk/app_rpt/ASL3 source was opened (GPL). `docs/ALLSTAR_TERMS.md`,
`docs/SERVICES.md`, `firmware/`, `site/` and `CLAUDE.md` were not touched;
the laptop updates the Ideas item, SERVICES.md and the workbench if Bruce
agrees.
