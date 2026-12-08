# StopWatch Voice Assistant

Agora voice assistant firmware for **M5Stack StopWatch C152 (ESP32-S3R8)**, built with ESP-IDF 5.5.4 for its 466 x 466 round display.

English | [Chinese](readme_CN.md)

## Features

- Touchscreen Wi-Fi setup and automatic reconnection.
- Bot Station pairing and automatic conversation start after binding.
- Two-way RTC audio with cloud AEC, noise suppression, and automatic gain control.
- Animated rabbit, clock, battery status, volume, and brightness controls.

## Build and Flash (macOS)

Requires Xcode Command Line Tools. Install them with `xcode-select --install` if needed.

```sh
brew install python cmake ninja
git clone https://github.com/qiuyanli1990/stopWatch.git
cd stopWatch
python3 scripts/bootstrap.py --install-idf
cp sdkconfig.local.example sdkconfig.local
bash scripts/idf.sh build
```

The default API endpoint is `https://botstation.agora.io/api`, and the hardware model is `stopwatch`. Edit `sdkconfig.local` to change them. Configure Wi-Fi on the device touchscreen.

List serial ports, then replace the example port below with your device's port:

```sh
ls /dev/cu.*
bash scripts/idf.sh -p /dev/cu.usbmodemXXXX flash
```

Firmware output: `build/stopwatch_mybot.bin`. If the device does not start after flashing, release BOOT and reset it. The USB serial port may change after boot; check the port again before opening the monitor:

```sh
bash scripts/idf.sh -p /dev/cu.usbmodemXXXX monitor --no-reset
```

## Usage

1. Power on and configure Wi-Fi on the touchscreen.
2. Enter the displayed pairing code in Bot Station to bind the device.
3. A conversation starts automatically after binding. Use the on-screen Start / Stop button to start or end a conversation.
4. Press the yellow A button to increase volume or the blue B button to decrease it.

## Audio and Subtitles

- G722, 16 kHz, 16-bit PCM, 20 ms audio frames.
- Cloud audio processing uses microphone audio and a software playback reference. Local microphone capture gain is 0 dB.
- The subtitle UI supports a transparent, centered overlay. Only RTC datastream is connected; **RTM subtitles are not implemented yet**.

See [board configuration](docs/STOPWATCH_BOARD_PORT.md) for pin mappings and hardware details, and [third-party notices](THIRD_PARTY.md) for dependencies and licenses.
