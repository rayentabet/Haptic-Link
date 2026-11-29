# Haptic-Link
HapticLink - EECE425

HapticLink converts text received over Wi-Fi into Morse vibrations and converts button-entered Morse into text displayed on a local web page. The ESP32 creates its own Wi-Fi network; an internet connection and external router are not required.

Hardware and wiring

Adafruit HUZZAH32 ESP32, powered through USB; one 3 V coin vibration motor; IRLZ44N N-channel MOSFET; 1N5822 flyback diode; two pushbuttons; 330 ohm and 10 kohm resistors; 10 nF ceramic and 100 uF electrolytic capacitors.

Disconnect USB before changing connections. All ground connections share the ESP32 GND.

GPIO27 -> 330 ohm resistor -> MOSFET Gate.
MOSFET Gate -> 10 kohm resistor -> GND.
MOSFET Source -> GND directly, without a series resistor.
ESP32 3V -> motor positive.
Motor negative -> MOSFET Drain.
1N5822 across the motor: striped cathode -> motor positive/3V; unstriped anode -> Drain.
10 nF ceramic across the motor: one terminal -> 3V, the other -> Drain.
100 uF electrolytic across the supply: positive -> 3V; negative striped terminal -> GND, not Drain.
Morse pushbutton -> between GPIO33 and GND.
Edit/submit pushbutton -> between GPIO15 and GND.

For the IRLZ44N with its printed face toward you and legs downward, Gate is left, Drain is middle, and Source is right. The metal tab is also Drain. Both buttons use internal pull-ups: released is HIGH and pressed is LOW. The motor must not be powered from a GPIO pin.

The shared board 3V motor supply is a prototype arrangement. Motor startup/stall current and regulator headroom are not guaranteed, and IRLZ44N low on-resistance is not specified at 3.3 V gate drive. Verify operation with Wi-Fi active and watch for resets or excessive heating.

Build and run

The project was developed with ESP-IDF 6.1.0 for target esp32. Open an ESP-IDF terminal, enter the project directory, and run:

idf.py set-target esp32
idf.py build
idf.py -p YOUR_SERIAL_PORT flash monitor

Replace YOUR_SERIAL_PORT with the connected board's port. On macOS, /dev/cu.SLAB_USBtoUART is one possible name; select the actual port on your computer. Close other serial monitors before flashing. Serial Monitor uses 115200 baud; Ctrl+] exits the ESP-IDF monitor. Machine-specific VS Code SDK paths and serial-port settings may need adjustment.

Connect the laptop to Wi-Fi network ESP32-Test using password esp32test. Open http://192.168.4.1/ or the address printed in Serial Monitor. Stay connected if the operating system reports no internet. The ESP32 assigns the laptop an IP address automatically. All page assets are included in the firmware, so editing main/index.html requires rebuilding and flashing.

Laptop to motor

Enter up to 64 characters using letters, digits, and spaces, then select Send vibration. The preview shows the corresponding Morse symbols. Accepted requests are queued; acceptance does not mean playback has finished. Four requests can wait while another is playing.

The nominal Morse unit is 200 ms. A dot is ON for one unit and a dash for three. OFF gaps are one unit between symbols, three between letters, and seven between words. Each gap is applied once. Consecutive requests have a seven-unit separation. GPIO27 uses 200 Hz PWM with 8-bit resolution and duty 230/256 during ON intervals. The motor is held LOW at startup and while idle.

Buttons to laptop

Use GPIO33 for Morse. Aim for 200 ms dots and 600 ms dashes. Presses below 400 ms are dots; presses from 400 ms to below 1.4 seconds are dashes. Keep within-letter release gaps below 600 ms. A 600 ms release finishes a letter. Letters concatenate; waiting longer does not insert a space. Hold GPIO33 for at least 1.4 seconds and release to insert one space. Invalid sequences produce '?'.

Short-press and release GPIO15 to backspace. Hold it for at least 1.4 seconds and release to submit the draft and start a new one. A pending letter is finished before editing/submission. Release GPIO33 before using GPIO15. Leading/repeated spaces are ignored; trailing spaces are removed on submission. An empty submission preserves the previous message.

The page automatically retrieves the latest submitted message. Drafts are visible in Serial Monitor, not on the page. Draft capacity is 128 characters; when full, the oldest character is dropped. Only the latest submission is retained, and all text is cleared by a reset.

HTTP interface

GET / serves the offline page.
POST /api/morse accepts a raw plain-text body, not JSON. Status codes: 202 queued; 400 empty/unsupported input; 413 over 64 bytes; 408 receive timeout; 503 playback queue full.
GET /api/messages returns the latest submission as plain text, initially empty. Reading does not consume it. The page requests it again 500 ms after each request completes and retries on connection errors.

Basic checks

Send T for one nominal 600 ms vibration. Send A for a dot followed by a dash. Enter a word through GPIO33, correct a character with GPIO15, and submit it; repeat with a second word. Confirm no unexpected resets or event-overflow warnings, including during motor playback.

For a boundary check, submit punctuation directly to the API; the web form normally prevents it:

curl -i -H "Content-Type: text/plain" --data "HELLO!" http://192.168.4.1/api/morse

Expect 400 and no queued playback. Another failure check is disconnecting/reconnecting laptop Wi-Fi: the page should show reconnection status, retain the last displayed message, and resume polling.

If event-queue overflow is reported, the decoder discards its partial letter and resynchronizes. Persistent warnings while idle warrant checking button wiring, grounding, and noise. If flashing fails, close the monitor, reconnect USB, and reselect the port. If the motor does not respond, check the direct Source-to-GND connection and diode orientation with power disconnected.

Source organization

main.c handles startup, HTTP routes, the playback queue, and the playback task. motor.c configures LEDC and controls the motor. button.c captures timestamped GPIO events. decoder.c handles debounce, Morse input, editing, submission, and protected text buffers. morse.c contains the shared lookup table; morse.h defines the timing unit. index.html contains the offline interface. CMakeLists.txt embeds that file into the firmware.


