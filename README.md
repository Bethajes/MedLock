# MedLock

A control box between the wall socket and an ultrasound machine. It accepts signed commands and cuts power only after the machine has been shut down, never during a scan.

## SMS dashboard

`index.html` is a single-page tool with no build step. It:

- writes signed, one-time SMS commands: Lock, Unlock, Warn and Status
- holds the ESP32 firmware and wiring for the [Wokwi](https://wokwi.com/projects/new/esp32) simulation, with copy buttons
- lists the setup steps and seven demo tests

Path of a command: SMS → Android phone (MacroDroid) → ntfy.sh → simulated ESP32 → relay.

### Run it

Open `index.html` in a browser. To use it on a phone, turn on GitHub Pages for this repository.

### Pairing

The page makes a random secret and channel on first use and keeps them in that browser. To use a second device, enter the same two values under **Pairing**. Do not commit them.

## Safety

This is a simulation. Never connect it to mains power. Real use needs electrical testing, a clinical safety review and regulator approval.
