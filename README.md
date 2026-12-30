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
| `simulation/` | ESP32 firmware, wiring and library list for Wokwi |
| `test/` | Tests of the safety logic: `sh test/run.sh` |

## Run it

1. Publish with GitHub Pages: Settings, Pages, Deploy from a branch.
2. Open the site and follow **Setup**. It fills your pairing code into the firmware when you copy it.

On a computer, `python3 -m http.server` in this folder also works.

## Security

The pairing code (channel and secret) is made at random in the browser. Do not commit it. Every command has a number and an 8-digit code signed with HMAC-SHA256, so a message cannot be forged or used twice. The bridge is a public service meant for testing only.

## Safety

This is a simulation. Never connect it to mains power. Real use needs electrical testing, a clinical safety review and regulator approval.
