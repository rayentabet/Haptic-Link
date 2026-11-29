# HapticLink

EECE425 Embedded and IoT Systems — ESP32 course project.

HapticLink converts laptop text into Morse vibrations and button-entered Morse into text on a local web page. The ESP32 creates its own Wi-Fi network and serves all web assets offline. No router or internet connection is required.

## Hardware and wiring

- Adafruit HUZZAH32 ESP32, powered through USB
- One 3 V coin vibration motor
- IRLZ44N N-channel MOSFET and 1N5822 flyback diode
- Two pushbuttons
- 330 Ω and 10 kΩ resistors
- 10 nF ceramic and 100 µF electrolytic capacitors

Disconnect USB before changing connections. All ground connections share ESP32 GND.

| Connection | Wiring |
| --- | --- |
| Motor control | GPIO27 → 330 Ω → MOSFET Gate |
| Gate pull-down | Gate → 10 kΩ → GND |
| MOSFET Source | Directly to GND, without a series resistor |
| Motor positive | ESP32 3V |
| Motor negative | MOSFET Drain |
| Flyback diode | Across motor: striped cathode to 3V, unstriped anode to Drain |
| 10 nF ceramic | Across motor: 3V to Drain; no polarity |
| 100 µF electrolytic | Positive to 3V, negative striped terminal to GND, not Drain |
| Morse button | Between GPIO33 and GND |
| Edit/submit button | Between GPIO15 and GND |

With the IRLZ44N's printed face toward you and legs downward, Gate is left, Drain is middle, and Source is right. The metal tab is also Drain. Both buttons use internal pull-ups: released is HIGH and pressed is LOW. Never power the motor from a GPIO pin.

The shared board 3V motor supply is a prototype arrangement. Startup/stall current and regulator headroom are not guaranteed, and IRLZ44N low on-resistance is not specified at 3.3 V gate drive. Validate operation with Wi-Fi active and watch for resets or excessive heating.

## Build and run

Developed with ESP-IDF 6.1.0 for target `esp32`. From the project directory in an activated ESP-IDF terminal:

```sh
idf.py set-target esp32
idf.py build
idf.py -p YOUR_SERIAL_PORT flash monitor
```

Replace `YOUR_SERIAL_PORT` with your board's port, for example `/dev/cu.SLAB_USBtoUART` on macOS. Close other serial monitors before flashing. The monitor uses 115200 baud; press `Ctrl+]` to exit. Configure your own SDK path and port if using the VS Code extension.

1. Connect the laptop to **ESP32-Test**, password **esp32test**.
2. Stay connected if the operating system reports no internet.
3. Open **http://192.168.4.1/** or the address printed in Serial Monitor.

The ESP32 assigns the laptop an IP address automatically. Rebuild and flash after editing `main/index.html`, because the page is embedded in the firmware.

## Laptop → motor

Enter up to 64 characters using letters, digits, and spaces, then select **Send vibration**. The page previews the Morse code. Four requests can wait while another is playing. Acceptance confirms queuing, not completed playback.

| Timing | Duration |
| --- | --- |
| Dot ON | 200 ms |
| Dash ON | 600 ms |
| Gap between symbols | 200 ms |
| Gap between letters | 600 ms total |
| Gap between words | 1,400 ms total |

Each gap is applied once. Consecutive requests have a seven-unit separation. GPIO27 uses 200 Hz PWM, 8-bit resolution, and duty 230/256 during ON intervals. The motor starts OFF and remains OFF while idle.

## Buttons → laptop

| Button action | Result |
| --- | --- |
| GPIO33 press below 400 ms | Dot; aim for 200 ms |
| GPIO33 press from 400 ms to below 1.4 s | Dash; aim for 600 ms |
| GPIO33 released for 600 ms | Finish the current letter |
| GPIO33 held at least 1.4 s, then released | Insert a space |
| GPIO15 short press and release | Backspace one character |
| GPIO15 held at least 1.4 s, then released | Submit the draft and clear it for the next message |

Keep within-letter release gaps below 600 ms. Letters concatenate; longer idle periods do not add spaces. Invalid sequences produce `?`. Leading/repeated spaces are ignored, and trailing spaces are removed on submission. Empty submissions preserve the previous message.

A pending letter is finished before backspace or submission. Release GPIO33 before using GPIO15. Drafts appear in Serial Monitor; submitted text appears automatically on the page.

## HTTP interface

| Route | Behavior |
| --- | --- |
| `GET /` | Serves the offline interface |
| `POST /api/morse` | Accepts a raw plain-text body, not JSON |
| `GET /api/messages` | Returns the latest submitted message as plain text; initially empty |

POST response codes: `202` queued, `400` empty/unsupported input, `413` over 64 bytes, `408` receive timeout, and `503` playback queue full.

Reading a submitted message does not consume it. The browser polls again 500 ms after each request completes and retries after connection errors.

## Limits and recovery

- Draft capacity is 128 characters; the oldest character is discarded when full.
- Only the latest submission is retained. Resetting clears all text stored in RAM.
- A 20 ms per-button interrupt guard and task-level debounce reduce button bounce.
- Event-queue overflow discards the partial letter and resynchronizes the buttons. Persistent warnings while idle warrant checking wiring, grounding, and noise.
- A network error during sending means delivery is unknown; the page does not automatically resend.
- The firmware has no motor feedback sensor to detect a stall or wiring fault.

## Basic checks

1. Send `T`: expect one nominal 600 ms vibration.
2. Send `A`: expect a dot, a short gap, then a dash.
3. Compose a word with GPIO33, correct it with GPIO15, and submit. Repeat with another word.
4. Repeat button input while motor playback is active; check for resets or overflow warnings.
5. Disconnect/reconnect laptop Wi-Fi; verify reconnection status and resumed message polling.

To check server-side validation, send punctuation directly to the API; the web form normally prevents it:

```sh
curl -i -H "Content-Type: text/plain" --data "HELLO!" http://192.168.4.1/api/morse
```

Expect `400` and no queued playback. These are verification steps, not a claim that every test has been completed on the hardware.

If flashing fails, close the monitor, reconnect USB, and reselect the port. If the motor does not respond, disconnect power and check the direct Source-to-GND connection and diode orientation.

## Source organization

| File | Responsibility |
| --- | --- |
| `main/main.c` | Startup, HTTP routes, playback queue and task |
| `main/motor.c` | LEDC configuration and motor control |
| `main/button.c` | Timestamped GPIO event capture |
| `main/decoder.c` | Debounce, Morse decoding, editing, submission and protected text buffers |
| `main/morse.c` | Shared letter/digit lookup table |
| `main/morse.h` | Configurable Morse time unit |
| `main/index.html` | Offline interface, preview and message polling |
| `main/CMakeLists.txt` | Component registration and embedded HTML |

Include source files, headers, HTML, both CMakeLists.txt files, and necessary SDK configuration in the project submission. Exclude generated `build/` directories and machine-specific editor settings.
