# MedLock

A control box between the wall socket and an ultrasound machine. It accepts signed commands and cuts power only after the machine has been shut down, never during a scan.

This repository holds the live dashboard and a [Wokwi](https://wokwi.com) simulation of the box.

```
SMS -> Android phone (MacroDroid) -> ntfy.sh -> ESP32 in Wokwi -> relay
                                        ^              |
                                    dashboard <--- box reports
```

## Files

| Path | What it is |
|---|---|
| `index.html`, `style.css`, `app.js` | Dashboard, no build step |
| `server.py` | Serves the dashboard on this computer and passes its commands to the bridge |
| `simulation/` | ESP32 firmware, wiring and library list for Wokwi |
| `test/` | Tests of the safety logic: `sh test/run.sh` |

## Run it

```
python3 server.py
```

Open http://localhost:8000 and follow **Setup**. It fills your pairing code into the firmware when you copy it.

GitHub Pages also works (Settings, Pages, Deploy from a branch), but there commands can only go by SMS. ntfy.sh [does not accept messages from web pages](https://blog.ntfy.sh/2026/12/16/abuse-cross-site-publishing), so the **Send over internet** button needs `server.py`.

## Security

The pairing code (channel and secret) is made at random in the browser. Do not commit it. Every command has a number and an 8-digit code signed with HMAC-SHA256, so a message cannot be forged or used twice. The bridge is a public service meant for testing only.

## Safety

This is a simulation. Never connect it to mains power. Real use needs electrical testing, a clinical safety review and regulator approval.
