# stopWatch MyBot app

Firmware for **M5Stack StopWatch C152 (ESP32-S3R8)**, based on the official
[M5StopWatch-UserDemo](https://github.com/m5stack/M5StopWatch-UserDemo)
hardware initialization and the Mosaico MyBot application.
See the [board configuration and source references](docs/STOPWATCH_BOARD_PORT.md).

ESP-IDF firmware that runs the Agora MyBot Device API flow on stopWatch.
The application issues a pairing code, waits for Bot Station binding, starts the
assigned conversation, and joins the returned RTC channel through the Agora RTSA
SDK using the App ID, channel, UID and RTC token returned by Bot Station.
The shared application layer keeps the reference project's Wi-Fi behavior,
pairing flow, RTC session lifecycle, captions and v3 touchscreen style. Physical
display, codec, battery and button bring-up is isolated in `main/board_port.c`.

The shared application layer is ported from development commit
`f97c0421f3178a4a6a39b0bf6787c6123e7dd60b`; it retains the v3 touchscreen style with a 466×466 round-screen layout
and current application behavior. See [SOURCE.md](SOURCE.md) for provenance
and [VERSIONING.md](VERSIONING.md) for the repository's version scheme.

## Download the build environment

ESP-IDF, the compiler, Python environment, third-party dependencies and build
outputs are **not included in this repository**. They are downloaded into this
project's own ignored directories. No neighboring project or global ESP-IDF
installation needs to be changed or activated.

The documented host is macOS. Install Python 3.10 or newer, Git, CMake, Ninja
and Xcode Command Line Tools. The host tests need Clang with ASan/UBSan support.
With Homebrew, install the additional tools using:

```sh
brew install python cmake ninja
```

If Xcode Command Line Tools are not already installed:

```sh
xcode-select --install
```

Clone and download the pinned environment:

```sh
cd stopWatch
python3 scripts/bootstrap.py --install-idf
```

Network access to GitHub, Espressif's download servers, the ESP Component
Registry and Python package indexes is required. Allow several gigabytes of
free disk space for the SDK, toolchain, downloaded components and build.

| Dependency | Exact revision |
| --- | --- |
| ESP-IDF | `735507283d5b2f9fb363a1901172dbd9e847945d` (5.5.4) |
| M5PM1 1.0.6 | `8f1f1a60b3040088cd0ca2b9eb9d024ccc4d907f` |
| M5IOE1 1.0.8 | `37db04861687858b6748f5dbd1a84439a6635c46` |
| Agora WebRTC reference | `b57d626c9a885c75a216a5b2deccc6bc2fe2e045` |

The bootstrap patches the WebRTC renderer's `esp_codec_dev` requirement to the
compatible 1.6 series. Cloud 3A uses the RTSA downlink PCM as the StopWatch
playback reference. See [THIRD_PARTY.md](THIRD_PARTY.md) for sources and licenses.
The wrapper checks ESP-IDF **5.5.4** and selects the **Xtensa ESP32-S3** compiler.
Use the wrapper even when another ESP-IDF version is active in the shell.

Registry component versions and hashes are retained in `dependencies.lock`.
The wrapper loads `scripts/component-constraints.txt` to prevent automatic
upgrades when conditional display dependencies are resolved on first setup.
Keep both files when cloning or exporting this application.

| Local directory | Created by | Contents |
| --- | --- | --- |
| `.tools/esp-idf/` | bootstrap | Pinned SDK checkout |
| `.tools/espressif/` | bootstrap | Compiler, ROM files and Python environment |
| `third_party/` | bootstrap | Pinned BSP and WebRTC source with integration patches |
| `managed_components/` | ESP-IDF component manager | Registry components |
| `build/` | firmware build | Configuration, object files, firmware and logs |
| `build-ui-host/` | UI tests | Host binaries and generated previews |

These directories are ignored by Git. Bootstrap again after a new clone;
Python environments and build directories contain paths to their own clone.

## Configure and build

The RTC credentials are assigned by Bot Station for each conversation. No local
App Certificate, WHIP URL or locally generated JWT is needed. Create your local
settings from the placeholder-only template:

```sh
cp sdkconfig.local.example sdkconfig.local
```

Edit `sdkconfig.local` with your Bot Station API settings if the defaults do not
match your deployment:

```text
CONFIG_MYBOT_DEVICE_API_BASE_URL="https://botstation.agora.io/api"
CONFIG_MYBOT_HARDWARE_MODEL="stopwatch"
```

The default Device API is `https://botstation.agora.io/api`; the default hardware
model is `stopwatch`. Access to Bot Station and its cloud conversation services is
required. Wi-Fi credentials are optional; configure them on the touchscreen
instead. `sdkconfig.local` accepts only `CONFIG_MYBOT_*` settings and is reapplied
on subsequent builds. Keep it, generated `sdkconfig`, and firmware images
containing credentials out of Git.

Build through the project wrapper:

```sh
bash scripts/idf.sh build
```

The first configuration downloads the managed components. The resulting
application is `build/stopwatch_mybot.bin`, with its ELF, bootloader and partition
table alongside it. Building does not flash a device or start a cloud session.

Flash the complete image and partition table on the connected StopWatch:

```sh
bash scripts/idf.sh -p /dev/cu.usbmodem1301 flash
```

Find the newly enumerated runtime CDC port after boot:

```sh
ls /dev/cu.*
bash scripts/idf.sh -p /dev/cu.usbmodemRUNTIME monitor --no-reset
```

Replace the example port names with your actual ports. Exit the monitor with
Ctrl+]. Use a data-capable cable on the board's USB connector.

## Run the tests

After configuration has downloaded the managed components:

```sh
bash tests/host/run_aec_tests.sh
bash tests/host/run_playback_tests.sh
bash tests/host/run_audio_performance_tests.sh
bash tests/host/run_audio_16k_tests.sh
bash tests/host/run_stream_message_tests.sh
bash tests/ui/run_ui_tests.sh
```

The AEC suite runs the production capture/routing code under ASan/UBSan with
mocked hardware and DSP services. The UI suite runs the actual LVGL renderer,
production UI callbacks and power service with fixtures. It covers navigation,
Wi-Fi, pairing, conversation controls, physical-button fallback, brightness
and battery handling; previews go to `build-ui-host/previews/` and `build-ui-host/previews-round/`.
Acoustic AEC quality, real battery behavior and live Bot Station connectivity
still require board and account validation.

The playback regression suite covers PCM-duration prebuffering, 50-102 ms input
gaps within a burst, an absolute 200 ms startup deadline, short utterance tails,
and re-arming after 500 ms of input inactivity. Playback targets 160 ms of PCM
at each burst start; the board also has a 60 ms I2S DMA buffer.
`MEDIA: Playback preroll released` reports the actual buffered duration and wait. `Playback
window` reports receive gaps separately from queue age and I2S write timing,
at the first 50 input frames, every 1500 frames and after input becomes idle.
Audio workers publish bounded snapshots; the existing lower-priority session
task prints them and reports uplink/downlink/Ref counters every 30 seconds.
State changes and rate-limited errors remain visible without periodic formatting
in the audio callbacks.

Speaker gain calibration explicitly uses the XiaoZhi StopWatch values,
`pa_voltage=5.0` and `codec_dac_voltage=3.3`, which are also the driver's
factory defaults. The UI default remains 70. On playback
open and volume changes, `Speaker gain applied` reports an actual readback of
DAC register 0x32; at volume 70 the expected value is 0xa8 / -11.5 dB.
At volume 100 expect 0xc6 / +3.5 dB. These are software calibration values,
not measurements of the physical amplifier supply voltage.

Microphone capture gain is explicitly set to 0 dB (unity, no added capture
gain), replacing the previous 30 dB setting. This lowers both user speech and
acoustic echo at capture; acoustic improvement still needs device validation.
Speaker volume and software Ref PCM are unaffected by the microphone setting.

Every 30 seconds, `PCM input16k` and `PCM speaker16k` report received PCM and
PCM successfully written to the speaker: sample count, peak, mean absolute amplitude, DC
mean, exact full-scale rail samples and largest adjacent-sample step (including
packet boundaries). The playback worker measures the PCM without modifying it;
only the session task formats the reports. The cloud-3A path uses native 16 kHz
PCM without capture, playback or Ref resampling. These statistics reset after each
report. A rail sample or large step alone does not prove audible clipping or
noise; compare both stages with the write-gap/error counters and an audio
recording. See [the playback comparison](docs/PLAYBACK_COMPARISON.md).

Runtime `ESP_LOG` messages are formatted once into the 16 KB USB log cache;
the low-priority USB task drains it without synchronous UART mirroring. Bootloader
and panic output retain the ESP-IDF console configuration. A disconnected or slow
USB host cannot block audio producers; overflow keeps the newest cached bytes.
The audio performance regression suite verifies cache wrapping/overflow, the
absence of UART calls in the log hook, ordered USB short-write retries across a
reconnect, and bit-exact Mic/Ref packing with the cheaper nonzero statistic.

## Pair and run

1. Boot the device and connect it to Wi-Fi using the touchscreen if needed.
   Wi-Fi setup closes automatically after the device gets an IP address. If a
   saved Wi-Fi connection fails, the setup screen opens so you can select a network.
2. For an unpaired device, the screen displays the large, centered six-digit
   MyBot pairing code. Claim the device in Bot Station. A saved binding is verified
   and reused without requesting another code.
3. Once binding is confirmed, the app automatically starts the Bot Station
   conversation, receives the assigned RTC credentials, and joins the RTC channel
   with the RTSA SDK.
   A centered bulb indicates the conversation state: connecting, listening,
   thinking, or speaking. During automatic startup the control shows
   **Connecting...** instead of offering to start again.
4. A compact **Stop** button above the volume slider closes RTC and stops the
   Bot Station session. It stays stopped until you press **Start** again. If
   startup fails, press **Retry**. Each boot automatically starts once after
   binding is confirmed; the button is hidden during pairing.

The v3 home dashboard shows hours and minutes in Beijing time (UTC+8), without
date, weekday, location or timezone captions. Wi-Fi status and the network name
remain visible. Tap the Wi-Fi badge to open setup.
The dashboard and setup pages share a playful cream/peach theme with little
clouds, polka dots and rounded pastel controls. The smiling bulb stays at the
center of the 466 x 466 round display: green for listening, yellow for thinking,
orange for speaking, red for conversation errors, teal while connecting and a
muted neutral while stopped. Small sparkles move during connection, thinking
and speaking. The Session timer, Voice/Live sidebar, Voice Assistant heading
and normal conversation-state captions are removed; pairing and error guidance
remain available.

Short-click the yellow **A** button (GPIO2) to start or stop a conversation.
It uses the same control path as the touchscreen.
Repeated commands are ignored while starting or stopping; before pairing it
does not start a session, and without Wi-Fi it opens setup. The compact screen
control remains above the volume slider.

The RTC `on_stream_message` parser accepts `user.transcription` and
`assistant.transcription` in a bounded parser task. The latest speaker's text
appears centered over the character, with a fully transparent background and
automatic wrapping; long text keeps its newest lines visible. No subtitle
panel or scrim hides the character. The 20 px subtitle font includes the basic
CJK unified ideographs, and bounded text updates preserve UTF-8 characters.
This receiver supports `data_channel=datastream`. Conversations that deliver
subtitles through RTM need an RTM receiver, which is not implemented in this
snapshot. Audio conversations still work, but RTM subtitles do not appear.
Receiving audio alone does not establish the subtitle delivery channel.

![Transparent subtitle layout preview](docs/images/stopwatch-subtitles.png)

The parser accepts direct/nested JSON and ordered segmented base64 messages
(`id|index|total|payload`, up to four parts). SDK callback buffers are copied
before return. Session generations prevent old queued transcripts from
reappearing after a restart. Logs contain role/length metadata, not transcript
contents. This is a latest-message view, not a chat archive.
During a running session, the 30-second diagnostics include RTSA stream callback
counts and parser queue, JSON, rejection, transcript and state counts. The first
three JSON envelopes report their structure without dialogue text. Zero callbacks
point to delivery/configuration; callbacks with no transcripts require checking
the parser counts and envelope format before changing the display.

The bottom slider controls speaker volume from 0 to 100 percent, including during
conversations. Tap its speaker icon to mute and restore the last nonzero volume.
The brightness button uses a sun icon and opens a sheet with a 10-100 percent
slider plus Dim, Balanced and Bright presets. The last brightness is saved in
NVS after adjustments settle and restored at startup. The header displays the
M5PM1 voltage-based battery estimate, low-charge color and charging indication;
missing or unreadable battery data has an explicit placeholder.
See [the v3 screen design and rendered previews](docs/V3_UI.md), or the
[v2 design baseline](docs/V2_UI.md).

Clock synchronization runs in the background as soon as Wi-Fi gets an IP,
using `ntp.aliyun.com` with `pool.ntp.org` as a fallback and no random startup
delay. A cold boot still waits for valid time before HTTPS and RTC authentication;
the screen uses the normal connecting prompt during this wait. Once the clock is
valid, later conversations proceed without waiting for another synchronization.
The dashboard displays a placeholder until the clock is valid; displaying local
time does not change the UTC clock used by authentication.

Only the long-lived MyBot device credential is stored locally. The pairing
code and temporary pair token stay in memory.

Conversation startup logs `agent_id` and `conversation_id` under `BOT_STATION`,
then the RTC channel, local UID and agent UID under `MYBOT_SESSION`. During an
active session, `MYBOT_SESSION` repeats both IDs and the Wi-Fi/RTC connection
state every 30 seconds, so a monitor attached after startup can identify the
current conversation. Stop logs include the conversation ID and stop reason.
The API's bound `agent_id` and a cloud ConvoAI task ID are different identifiers;
keep `conversation_id` and channel alongside the bound agent ID when correlating
with cloud logs. RTC tokens and other bearer credentials are not printed.

## Audio and memory

PSRAM, display and codec initialization are owned by the selected board port.
Large audio rings and
long-lived PCM buffers use external RAM; DMA buffers remain allocated by the
board BSP and peripheral drivers. The MyBot RTSA provider requests 16 kHz,
16-bit mono G722 audio in both directions. The Device API conversation request
declares G722 with a 20 ms packet interval, matching the RTC provider. With
cloud 3A enabled, the ES8311 ADC, DAC and shared I2S bus all run at 16 kHz.
RTSA's decoded mono PCM goes directly to the speaker without resampling.
Each uplink frame contains 320 interleaved Mic/Ref pairs (1280 bytes / 20 ms).
The local-AEC fallback retains its 48 kHz board interface and resamplers.

The board audio configuration follows the XiaoZhi StopWatch reference while
retaining 16 kHz: BCLK-derived ES8311 clock, explicit 5 ms software reset,
one mono duplex codec, IOE pin10 PA control and explicit PMIC boost enable.
The I2S geometry is six 10 ms DMA buffers: 160 frames per descriptor at
16 kHz. The render FIFO is scaled to 5460 bytes to retain about 170 ms of
PCM capacity rather than tripling its duration. Preroll remains 160 ms.
Playback PTS derives from the cumulative sample count, including fractional
milliseconds across unusual packet sizes.

Capture and playback acquire the shared codec independently. The device opens
once for the first user and closes after both users release it, so stopping one
direction cannot suspend the other. See [the XiaoZhi comparison](docs/XIAOZHI_STOPWATCH_AUDIO_COMPARISON.md)
for the alignment scope and the remaining differences in RTC/playback buffering.

USB UAC continues to advertise a 48 kHz stereo speaker input and mono microphone
output. The 16 kHz microphone is copied to a separate bounded USB ring; only
the UAC input task resamples that copy to 48 kHz when the host records audio.
RTC capture never waits for USB or executes its sample conversion, and USB
never performs a second hardware microphone read. Reconnects and forwarding
changes invalidate cached USB conversion tails. USB speaker capture remains
48 kHz and does not reconfigure the board's I2S clocks.

To pair the device again, clear the `device_token` value in the `bot_station`
NVS namespace before booting it. Wi-Fi settings are stored separately.

Hardware acceptance still needs to check Wi-Fi provisioning, pairing and binding,
RTSA connectivity, microphone capture, AEC performance, and speaker playback on
the target stopWatch revision.

## Echo cancellation

Cloud 3A performs AEC, ANS and AGC in the cloud. The StopWatch has an ES8311
codec and speaker amplifier but its captured DAC-reference slot was silent in
the device dump, so the firmware uses the RTSA downlink PCM as the digital
playback reference. The board-specific codec and reference-channel details
belong in `docs/STOPWATCH_BOARD_PORT.md` and the stopWatch backend.

The capture path is:

```text
RTSA G722 -> decoded 16 kHz mono PCM -> ES8311 16 kHz speaker
  -> after a successful speaker write: software playback-reference ring, 16 kHz

ES8311 16 kHz mono ADC capture, gain 0 dB
  + software playback-reference ring
  -> interleave [microphone, playback reference]
  -> 16 kHz / 16-bit / 20 ms stereo PCM uplink to RTSA's G722 encoder
```

Capture uses blocking I2S reads without a second software pacing clock. The
playback-reference ring, queues and PTS reset between conversations. If the
speaker has not received audio yet, the reference channel is temporarily
zero-filled; once RTSA playback starts, the right channel contains the actual
downlink PCM sent to the speaker.

During playback, `MEDIA: Cloud 3A software Ref` must report nonzero reference
frames. The underflow counter should remain low; these counters verify routing
and scheduling but do not by themselves measure echo reduction or ERLE.

For a local-AEC fallback A/B comparison (`CONFIG_MYBOT_CLOUD_3A` disabled), enable
`CONFIG_MYBOT_AEC_BYPASS=y` in menuconfig
and build a diagnostic firmware. This preserves mic/ref capture and resampling
while bypassing cancellation, and prints an explicit bypass warning at boot.
Disable it for normal firmware; its default is off.
This local switch does not bypass cloud 3A cancellation.

Real-device acceptance should compare normal and bypass firmware at the same
distance, room conditions and volume:

| Scenario | Check |
| --- | --- |
| Bot speaks, user silent | Playback reference is present; the uplink recording has substantially less bot playback and does not trigger self-replies. |
| User speaks, bot silent | Speech remains clear, continuous and intelligible. |
| Both speak | The user can interrupt; AEC must preserve the user's speech during playback. |
| Low, medium and high speaker volume | Check residual echo and `mic_clip`; repeat after Stop/Start to verify filter reset. |

Host regression tests run the actual capture and AEC routing code with mocked
codec, AEC and resampling APIs:

```sh
bash tests/host/run_aec_tests.sh
bash tests/host/run_audio_16k_tests.sh
```

They check paired channel order, arbitrary input splits and output frame sizes,
continuity, reset and initialization failures, missing reference configuration,
processing failures and queue overflow under ASan/UBSan. They exercise normal
and bypass builds at AEC chunk sizes 160, 256 and 512. They verify software
routing and memory safety, while acoustic performance requires the board tests.
The native-16-kHz suite also runs production media, capture, UAC and audio-render
wrapper code. It checks exact playback PCM, fractional-packet PTS, 16 kHz
hardware capture configuration, Mic/Ref channel identity, failed writes,
session restart, and independent 48 kHz USB conversion with irregular callback
sizes and reconnects. Hardware, task scheduling and DSP remain substituted in
host tests.
