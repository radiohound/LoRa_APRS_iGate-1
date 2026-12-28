# LacfFrame: LACF 3.0.0-dev.2 (a draft, experimental, frame type 3C FF 03)

MIT (see LICENSE). LACF is co-developed with Fabrice Morel, F4MLV (moricef), who wrote the native frame it builds on and the dev.2 changes.

* `src/hb3.c`, `hb3.h`: the C reference from moricef/aprs-compression-proposal, branch proposal-3.0.0-dev.2 at 5b48f23.
* The other codec files and tables: `lib/LacfFrame` from moricef/LoRa_APRS_Tracker, branch experiment/lacf-3-dev2.
* `src/lacf_link.*`: what this firmware needs around it (receive, send, relay, capability bytes). The RXT scales in it are F4MLV's.
