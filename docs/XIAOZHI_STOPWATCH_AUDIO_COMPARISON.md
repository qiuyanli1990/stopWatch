# StopWatch audio comparison with xiaozhi-esp32

Comparison and alignment date: 2026-12-08.

Reference: `78/xiaozhi-esp32`, main tree
`c5bc84c68bf882dfd78cad83b2b7e7897d449b8a`, downloaded from GitHub for this
comparison. The exact version of the reference firmware tested on the device
has not been identified; current main is the source baseline, not proof of its
configuration. Local values below describe the cloud-3A build with microphone
capture gain explicitly set to 0 dB at the user's request.

## Implemented alignment

At the user's request, the local board configuration is now aligned while
keeping the hardware and RTSA sample rate at 16 kHz and microphone gain at 0 dB:

| Setting | Current local implementation |
| --- | --- |
| Codec clock | `use_mclk=false`, BCLK-derived internal clock |
| DMA time | Six 160-frame descriptors at 16 kHz = 60 ms |
| Codec reset | REG00=0x1f followed by a 5 ms hold before initialization |
| Cloud-3A device | One ES8311 BOTH / IN_OUT device, mono ADC and DAC |
| Shared lifetime | `duplex_codec_acquire/release` opens once and closes after the last user |
| Hardware reference | Disabled in cloud mode; Mic/Ref uplink still uses software Ref |
| PA | IOE pin10 high; codec PA pin NC; no GPIO14 output control |
| Power | Explicit PMIC boost enable; IO expander communication at 100 kHz |
| Gain calibration | Explicit PA=5.0 / DAC=3.3, equivalent to the previous defaults |
| Mic gain | 0 dB as separately requested, rather than the reference's 30 dB |

Cloud playback writes PCM directly to the shared codec through the existing
render gate; the legacy I2S renderer would independently close the same device.
The 16 kHz mono capture is still packed with software Ref into two-channel
Mic/Ref uplink PCM. USB microphone conversion remains in its independent task.

RTSA/G722, 20 ms packets, software preroll/FIFO, task priorities and the pinned
IDF remain specific to this app. Changing them to the reference's Opus service
and IDF is not part of the board alignment. Charging-current programming and
non-audio board features are also retained. The local-AEC fallback still uses
48 kHz stereo capture and separate ADC/DAC instances; it shares the new clock,
reset, PA and DMA-time settings.

Host regression exercises the production duplex lifetime, failed opens,
volume-setup rollback, single-direction closes, restart, mono capture and
bit-exact Mic/Ref routing. Acoustic quality and actual power/clock behavior
still need device validation; a successful build or host test cannot establish
that background noise or stuttering is resolved.

The following sections preserve the **pre-alignment comparison**. Their
"This app" column and local line numbers describe the earlier source snapshot,
not the implementation table above. Sound quality and relative loudness are
the user's device observations; the source comparison does not establish their
root cause.

## Main findings

1. The codec clock source differs: the reference StopWatch board explicitly
   passes `use_mclk=false`; this app sets `true`. In the ES8311 driver this
   selects BCLK-derived internal clock versus the external MCLK input.
2. The reference DMA budget is 60 ms at 24 kHz; this app uses 30 ms at 16 kHz.
   Its hardware buffer can therefore cover a longer scheduling stall, all
   other conditions being equal. This does not demonstrate an underrun here.
3. The reference opens one bidirectional ES8311 device with mono capture and
   playback. This app creates separate ADC and DAC instances and requests
   stereo capture plus mono playback on the same I2S data interface.
4. The reference issues an explicit ES8311 reset with a 5 ms hold before codec
   construction. This app relies on the codec driver's initialization.
5. The source does not show a lower DAC volume setting in this app. Both use
   the library volume curve and equivalent 5.0/3.3 hardware-gain calibration.
   Low playback loudness needs comparison of supplied PCM levels, register
   readbacks and amplifier state, not a conclusion based on slider value alone.

## Configuration matrix

| Boundary | Reference StopWatch | This app | Interpretation |
| --- | --- | --- | --- |
| Hardware I2S rate | 24000 Hz input/output | 16000 Hz input/output with cloud 3A | Different codec clock/divider and bandwidth settings |
| Hardware PCM API | 16-bit mono input/output | 16-bit stereo input, mono output | This app needs mixed-format duplex handling |
| Initial I2S wire format | Stereo, 16-bit Philips/I2S, MCLK multiple 256 | Same initial format and default MCLK multiple | Initial framing is equivalent; codec open can reconfigure it |
| I2S pins | MCLK18, BCLK17, WS15, DOUT21, DIN16 | Same | No pin-map mismatch found |
| ES8311 clock selection | `use_mclk=false` | `use_mclk=true` | A direct, isolated clock-source A/B is useful |
| DMA descriptors | 6 | 6 | Same count |
| Frames per descriptor | 240 at 24 kHz = 10 ms | 80 at 16 kHz = 5 ms | Total nominal DMA time: 60 ms versus 30 ms |
| TX auto-clear | `auto_clear_after_cb=true` | `auto_clear=true`, the IDF alias for that field | Both clear to silence when data is absent |
| Codec/device ownership | One `WORK_MODE_BOTH` codec, one `TYPE_IN_OUT` device | One DAC/OUT and one ADC/IN instance | Shared registers and format lifecycle deserve validation |
| Codec reset | Write REG00=0x1f, wait 5 ms before driver initialization | Driver initialization only | Different startup sequence |
| Codec PA pin | `GPIO_NUM_NC` | GPIO14 for DAC, NC for ADC | Different GPIO ownership/lifecycle |
| IO expander PA enable | IOE pin10 driven high during board initialization | IOE pin10 high in speaker initialization; GPIO14 also driven | Both enable IOE pin10, but lifecycle differs |
| Codec power | IOE pin3 high | IOE pin3 high | Same intended enable state |
| PMIC boost | Explicit `setBoostEnable(true)` | No explicit boost-enable call | Actual boost state and its connection to the speaker supply are unverified |
| IO expander output drive | Explicit push-pull | `pinModeWithRes(..., OUTPUT)` | Local M5IOE1's OUTPUT branch already selects push-pull; not an established mismatch |
| DAC gain calibration | Explicit PA=5.0, DAC=3.3, PA gain=0 | Unspecified struct fields use library defaults PA=5.0, DAC=3.3, PA gain=0 | Equivalent software compensation |
| Volume API | `esp_codec_dev_set_out_vol` | Same | No app PCM multiplier found in either inspected output path |
| Expected DAC setting at volume 70 | -11.5 dB, REG32=0xa8 with this driver mapping | Same expected setting | Verify on actual firmware |
| Expected DAC setting at volume 100 | +3.5 dB, REG32=0xc6 with this driver mapping | Same expected setting | A reference source match does not prove actual register state |
| Microphone input gain API | 30 dB | 0 dB | Intentional local diagnostic setting; affects capture, not speaker volume |
| Downlink codec | Opus; default service frame duration 60 ms, metadata can change decode settings | RTSA G722, 16 kHz, 20 ms | Network, decoder and source signals are different |
| Output conversion | Resamples when decoded rate differs from 24 kHz hardware | No resampling in cloud-3A playback | Resampling alone is not an explanation for this app's noise |
| Output pipeline | Decode queue -> Opus decoder -> PCM queue -> output task -> codec write | RTSA PCM callback -> packet queue/preroll -> av_render FIFO/worker -> codec write | Different scheduling and starvation boundaries |
| Queues | Default 20 compressed packets and 2 PCM tasks | 32 PCM packet slots, 5460-byte renderer FIFO | Queue capacity is not a measured prebuffer duration |
| App startup prebuffer | No corresponding duration-based threshold in inspected AudioOutputTask | Target 160 ms, absolute wait limit 200 ms, re-arm after 500 ms idle | This app already has substantial app-level preroll |
| Output task scheduling | Audio output priority 4; Opus codec priority 2 | Packet worker priority 16/core1; ARender priority 20 | This app is not simply using a lower output priority |
| Core dependency declarations | `esp_codec_dev ~1.6.2`, IDF >=6.0.1 | Locked codec dev 1.6.2, pinned IDF 5.5.4 | Compare actual built versions before attributing driver behavior |

The reference's decode queue can hold about 1.2 seconds at its default 60 ms
packet duration, but it does not wait to accumulate 1.2 seconds before playback.
This app's 5460-byte FIFO holds at most about 170 ms of 16 kHz mono PCM before
queue overhead. Neither number establishes the live buffering delay.

## Important driver details

### Clock source

The board-specific final `false` argument to `Es8311AudioCodec` is the
`use_mclk` parameter. Its meaning is easy to miss because the common codec
constructor defaults this parameter to `true`.

Both projects still configure GPIO18 as the ESP I2S MCLK output. The reference
setting changes which clock ES8311 uses internally; it does not imply GPIO18 is
absent or that all ESP-side MCLK generation is disabled.

In the local ES8311 driver, `use_mclk=false` changes clock-manager REG01's clock
source bit and REG02's multiplier setup. A clock-source A/B should change this
parameter consistently for ADC and DAC and keep sample rate, volume, microphone
gain and audio content fixed. A difference in these registers is a configuration
fact, not proof of clock instability or the cause of background noise.

### Separate ADC and DAC instances

The local `esp_codec_dev` 1.6.2 driver has an open-reference manager. The
second `es8311_codec_new` for the same device skips full hardware initialization
when the first instance is still open. It would be inaccurate to conclude that
merely creating two instances necessarily resets the codec twice.

Enabling each instance still calls `es8311_start`, and `set_fs` programs shared
clock/format registers. In addition, opening stereo RX with mono TX enters the
I2S data driver's format-compatibility logic, which can reconfigure/extend slots.
The reference uses a simpler one-device, mono duplex lifecycle. These are
boundaries to inspect with register/format traces, not a confirmed continuous
playback defect.

The local first codec instance is the speaker and enables DAC reference by
default. The later ADC configuration requests `no_dac_ref=true`, but its
construction does not execute full initialization again. Therefore the desired
REG44 setting cannot be inferred solely from the ADC config struct. Cloud 3A
uses ADC slot0 plus software Ref rather than the hardware reference slot.

### Loudness and power

Both inspected output paths pass PCM to `esp_codec_dev_write` and use the
hardware codec's volume control. This app already reports actual REG32 readback
after opening playback and changing volume. At volume 100, check for
`dac_reg=0xc6 dac_db=3.5`; at volume 70, check for `0xa8 / -11.5 dB`.

The reference explicitly enables the PMIC boost converter. The local PMIC
`begin` implementation initializes communication and reads a state snapshot; it
does not itself explicitly enable boost. This leaves a real initialization
difference, but it does not establish that boost is currently off, nor that its
output powers the speaker amplifier on the tested board revision. Check the
schematic and read back the power state before treating it as a loudness cause.

The reference drives IOE pin10 high and leaves the codec PA GPIO as NC. This app
also drives IOE pin10 high and uses GPIO14 following the factory StopWatch HAL.
Do not remove GPIO14 simply because the reference does not use it; confirm the
board revision and actual amplifier control first.

## Suggested validation order

1. Compare a local known PCM speech clip at volume 100 using the same hardware
   rate and input level in both playback paths. Use a repeatable 1 kHz tone to
   compare gain separately. This separates supplied audio level and network
   jitter from board playback behavior. Read REG32 while playing and compare
   pre-DAC PCM RMS; the existing server dump is not a synchronized capture of
   this app's local speaker-write boundary.
2. A/B only `use_mclk`: keep the current 16 kHz rate and compare the existing
   external-MCLK selection with the reference's BCLK-derived selection. Capture
   the same playback and the clock-manager register values.
3. A/B DMA time: at 16 kHz, six descriptors of 160 frames reproduce the
   reference's nominal 60 ms hardware buffer. Copying its 240-frame constant
   would instead produce 90 ms here. Compare actual write gaps/underruns; do not
   change the software preroll and hardware DMA budget together.
4. Validate reset and codec ownership: add the reference reset sequence as a
   separate experiment, then evaluate a single duplex device with a consistent
   hardware format. Preserve the 0 dB microphone setting and software Mic/Ref
   uplink contract; changing ownership requires capture/USB/session lifecycle
   regression checks.
5. Consider a 24 kHz board-interface comparison only after the isolated checks.
   RTSA is still 16 kHz here, so 24 kHz hardware needs explicit 16->24 kHz
   playback conversion, 24->16 kHz capture conversion and a consistent software
   reference timeline. Changing one sample-rate macro is insufficient.

## Source references

All GitHub links below pin the inspected commit.

- [Reference board rate and pins](https://github.com/78/xiaozhi-esp32/blob/c5bc84c68bf882dfd78cad83b2b7e7897d449b8a/main/boards/m5stack/stopwatch/config.h#L6)
- [Reference board power/PA initialization](https://github.com/78/xiaozhi-esp32/blob/c5bc84c68bf882dfd78cad83b2b7e7897d449b8a/main/boards/m5stack/stopwatch/m5stack_stopwatch.cc#L148)
- [Reference board use_mclk=false](https://github.com/78/xiaozhi-esp32/blob/c5bc84c68bf882dfd78cad83b2b7e7897d449b8a/main/boards/m5stack/stopwatch/m5stack_stopwatch.cc#L272)
- [Reference ES8311 gain, reset and ownership](https://github.com/78/xiaozhi-esp32/blob/c5bc84c68bf882dfd78cad83b2b7e7897d449b8a/main/audio/codecs/es8311_audio_codec.cc#L9)
- [Reference DMA constants](https://github.com/78/xiaozhi-esp32/blob/c5bc84c68bf882dfd78cad83b2b7e7897d449b8a/main/audio/audio_codec.h#L15)
- [Reference output worker](https://github.com/78/xiaozhi-esp32/blob/c5bc84c68bf882dfd78cad83b2b7e7897d449b8a/main/audio/audio_service.cc#L326)
- [Reference queues and default packet duration](https://github.com/78/xiaozhi-esp32/blob/c5bc84c68bf882dfd78cad83b2b7e7897d449b8a/main/audio/audio_service.h#L40)
- [Reference dependency declarations](https://github.com/78/xiaozhi-esp32/blob/c5bc84c68bf882dfd78cad83b2b7e7897d449b8a/main/idf_component.yml)
- Local board: `main/board_port.c:209`, `main/board_port.c:234`.
- Local power/PA: `main/board_power.cpp:24`, `main/board_power.cpp:76`.
- Local format/DMA: `main/audio_format.h:5`.
- Local mic gain: `main/usb_capture.c:63`.
- Local output/queues: `main/media.c:285`, `main/media.c:366`,
  `main/media.c:546`, `main/media.c:675`, `main/playback_preroll.h:7`.
- Local RTSA configuration: `main/rtsa.c:295`.
- Local ES8311 driver: `managed_components/espressif__esp_codec_dev/device/es8311/es8311.c:415`,
  `managed_components/espressif__esp_codec_dev/device/es8311/es8311.c:620`,
  `managed_components/espressif__esp_codec_dev/device/es8311/es8311.c:744`.
- Local I2S mixed-format handling:
  `managed_components/espressif__esp_codec_dev/platform/audio_codec_data_i2s.c:432`.
