# Talking from the web page: what an HTTPS page on the radio needs

RC1 job 20 research (branch `cloud/rc1-20-research`, 2026-12-26). No code.
Facts from ShackBox's own firmware docs, TI SimpleLink's published
documentation, and the browsers' published secure-context rules. No GPL
source was read.

## Why this question exists

"Talking from the web page" means the microphone of the phone or computer
that has the radio's Wi-Fi page open sends voice to the radio (web mic for
DV / SSB, `docs/WEB_MIC_DV.md`, paths A and B). A browser gives
`navigator.mediaDevices.getUserMedia` **only in a secure context** — an
`https://` page, or `http://localhost` and the loopback range. The radio's
page is plain **HTTP on port 80**, and a private address such as
`http://192.168.1.50` is **not** a secure context, so on any current browser
the page cannot open the microphone at all. (MDN "Secure contexts";
Chromium "Deprecating Powerful Features on Insecure Origins", which lists
`getUserMedia`; Chrome since M74 does not even expose `mediaDevices` on an
insecure origin.)

So "talk from the page" rests on one firmware capability that does not exist
yet: **the radio serving its page over HTTPS**. This document is the
answer to "what would that take", kept apart from `WEB_MIC_DV.md` (which
covers the whole web-mic feature and lists the work-around routes for the
bench and beta); the same HTTPS server would also encrypt Web PTT and the
login, which today are plain HTTP (`firmware/docs/WEB_PTT.md`,
`firmware/docs/WEB_LOGIN.md`: "HTTPS on the radio is a separate, larger
piece of work").

## The radio's web server today (firmware facts)

- The Wi-Fi module is a **TI SimpleLink CC3120-class network processor**
  (`src/wifi/nwp.c`), a separate chip that runs the TCP/IP stack; the ARM
  talks to it over SPI with TI's host driver (`src/third_party/simplelink`).
- ShackBox's web server and every outward fetch are **plain HTTP/TCP**:
  `app/http_req.h` and `wifi/tcp_client.h` open ordinary sockets. None of
  the module's secure-socket calls are used
  (`firmware/docs/HAMCLOCK_WEB.md`, "Can the radio fetch SWPC itself?").
- For *outgoing* TLS (a **client**, e.g. fetching HTTPS weather/QRZ) the
  module can in principle do `SL_SEC_SOCKET` / `SL_SO_SECMETHOD` with a
  trusted root written to its serial flash (`sl_FsOpen`); ShackBox does not
  do that yet and the Wi-Fi certificates wait on issue #108. That is the
  **client** side. Serving the page over HTTPS is the **server** side, a
  different socket option and a different key/cert.

## What an HTTPS page on the radio needs

A server-side TLS socket on the CC3120-class NWP, with a key and
certificate in the module's file system. In SimpleLink terms:

1. **A listening secure socket on 443.** `sl_Socket(AF_INET, SOCK_STREAM,
   SL_SEC_SOCKET)`, then set the secure-socket options — the TLS method
   (`SL_SO_SECMETHOD`, e.g. TLS 1.2) and the file names of the server
   certificate and private key (`SL_SO_SECURE_FILES_CERTIFICATE_FILE_NAME`,
   `SL_SO_SECURE_FILES_PRIVATE_KEY_FILE_NAME`) — then `sl_Bind` /
   `sl_Listen` / `sl_Accept`. The NWP does the handshake and the record
   layer; the ARM reads and writes plaintext as with the plain socket. This
   is TI's documented server-side TLS flow for the CC3120; **it has not been
   tried on the IC-705's module and its service pack**, so the first step is
   to prove it works at all on this radio (one port-443 socket, a test key,
   one page loaded).
2. **A per-radio key and certificate**, written once to the module's serial
   flash (`sl_FsOpen` / `sl_FsWrite`; a flash write ShackBox does not make
   today and that needs Bruce's OK, like #108's root-cert write). The key
   is generated **on the user's PC by shackbox-setup**, one per radio,
   **never in the repo, a log, a screenshot or a bug report**; the private
   key never leaves the module after it is loaded.
3. **The RAM and the connection limit.** TLS adds a record buffer and
   handshake state in the NWP; how many concurrent secure sessions the
   CC3120 on this radio allows (likely one or two) must be measured. The
   ARM's heap cost is small (it still sees plaintext); the NWP's is the
   limit to watch.
4. **A way the browser will trust the certificate.** A radio-generated cert
   is not signed by a public CA, so the browser must be told to trust it:
   - **iOS/iPadOS Safari:** the cert installed as a configuration profile
     **and** "full trust" turned on (Settings > General > About >
     Certificate Trust Settings). This is the only route that gives iPhones
     the microphone **without a warning every time**.
   - **Android Chrome:** a user-installed CA is accepted.
   - **Desktop Chrome/Firefox:** install the cert, or click through the
     self-signed warning (route 1b in `WEB_MIC_DV.md`; whether a browser
     then exposes `getUserMedia` after a click-through is **not verified** —
     test on Bruce's own phone and laptop first).

A self-signed cert with no install works after a click-through on desktop
and Android, and (after "visit this website") often on iOS Safari, but it
trains users to click through warnings and shows a red bar each time. The
clean release route is the installed per-radio cert (route 1).

## What it buys beyond the microphone

The same HTTPS server closes the plain-HTTP limits already written up:

- **Web PTT** (`firmware/docs/WEB_PTT.md`, "Nothing is encrypted"): today
  anyone on the same Wi-Fi who sees the login or the cookie can act as the
  page; the PTT gate's HMAC stops replay and forgery but not an
  eavesdropper who has the password. HTTPS encrypts the login and the
  commands.
- **The login/cookie** (`firmware/docs/WEB_LOGIN.md`, "Limits"): the cookie
  and POST body stop being readable on the wire.
- **TCI** and the data pages, for the same reason.

It does not remove the console-password gate or `tx_guard`: those still
hold. Talking from the page still keys only through `radio_tx_ask(…,
TXG_SRC_WEB)` and stays bench-locked (`GEN_TX_BENCH_WEBPTT`).

## Recommendation for the release, and the first step

- **This release (rc.1):** ship the page as plain HTTP, mic off. The page's
  JS already checks `window.isSecureContext` and `navigator.mediaDevices`
  and says why the mic is off (`web/webmic.js`). For the bench and beta,
  the no-radio-change routes in `WEB_MIC_DV.md` stand: the Chrome
  `#unsafely-treat-insecure-origin-as-secure` flag (desktop/Android) and a
  `localhost` relay on a laptop.
- **The first firmware step**, for the laptop session that has a radio:
  **prove the NWP's TLS server socket on this radio** — open a port-443
  secure socket with a throwaway test key, serve one small page, and
  measure (a) that any browser completes the handshake, (b) the NWP's
  concurrent-secure-connection limit, and (c) the RAM used. Everything else
  (shackbox-setup generating a per-radio key, the `sl_FsWrite` to the
  module, the trust steps per OS) only matters once that handshake is shown
  to work on the IC-705's own module and service pack.

## Not an alternative: WebRTC / a cloud relay

A phone could reach the radio through a cloud server (WebRTC/TURN), which
would be a secure context and dodge the cert problem. It is **not
recommended**: it sends the operator's voice through a third party, needs an
always-on server, and defeats the "no laptop, no account, works off-grid"
goal. The radio-served HTTPS page keeps everything on the local Wi-Fi.

## Sources

- MDN, *Secure contexts*:
  https://developer.mozilla.org/en-US/docs/Web/Security/Secure_contexts
- Chromium, *Deprecating Powerful Features on Insecure Origins* (lists
  `getUserMedia`; the `chrome://flags/#unsafely-treat-insecure-origin-as-secure`
  setting):
  https://chromium.org/Home/chromium-security/deprecating-powerful-features-on-insecure-origins
- TI SimpleLink Wi-Fi (CC3120/CC3220) host driver and *Secure Sockets*
  documentation: server-side TLS with `SL_SEC_SOCKET`, `SL_SO_SECMETHOD`
  and the certificate/key file options, and `sl_FsOpen`/`sl_FsWrite` for
  files in the NWP's serial flash (TI SimpleLink SDK programmer's guide).
- ShackBox firmware: `firmware/docs/HAMCLOCK_WEB.md` ("Can the radio fetch
  SWPC itself?"), `firmware/docs/WEB_PTT.md`, `firmware/docs/WEB_LOGIN.md`,
  `docs/WEB_MIC_DV.md` ("(a) The secure-page problem"), `src/wifi/nwp.c`,
  `app/http_req.h`, `wifi/tcp_client.h`.
