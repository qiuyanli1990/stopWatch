# StopWatch / Mosaico playback comparison

## Sources inspected

- StopWatch: `main/media.c`, `main/board_port.c`, `main/usb_capture.c`.
- Mosaico: `../mosaico-mybot/main/media.c` and
  `../mosaico-mybot/third_party/esp-mosaico-bsp/components/esp-mosaico-bsp/onboard/audio.c`.
- Same-board factory reference:
  `third_party/m5-stopwatch-userdemo/main/hal/hal_audio.cpp`.
- Both projects' `esp_codec_dev` 1.6.2 I2S and ES8311 implementations.

## Playback boundaries

| Boundary | StopWatch | Mosaico |
| --- | --- | --- |
| Downlink | RTSA G722, decoded 16 kHz mono PCM, normally 20 ms | WebRTC Opus, 48 kHz mono |
| App playback conversion | None in cloud-3A mode; decoded PCM stays 16 kHz | No equivalent extra 16 -> 48 kHz stage |
| Render queue | 5460-byte PCM FIFO, threshold 0; app applies initial preroll | 16 KB render FIFO plus decoder FIFO and render threshold |
| Final write | `audio_render_write` -> `esp_codec_dev_write` | Same APIs |
| Output format | 16 kHz, 16-bit mono | 48 kHz, 16-bit mono |
| Volume | `esp_codec_dev_set_out_vol`, UI default 70 | Same API and default |
| Echo reference | Successful 16 kHz playback writes -> software Ref, without conversion | ES8311 hardware DAC reference |

The I2S data driver and ES8311 implementation match between the two projects.
Both start with stereo Philips I2S slots, then open mono playback. The StopWatch
factory HAL also opens mono playback (at 44.1 kHz). These sources do not support
attributing the static to mono playback alone or copying Mosaico's AEC routing
onto this board.

## Corrected gain calibration

StopWatch explicitly supplied `pa_voltage=3.3`, `codec_dac_voltage=3.3`.
Mosaico supplies `5.0` and `3.3`; the StopWatch factory HAL leaves `hw_gain`
unspecified, which selects the same library defaults as Mosaico.

The driver calculates:

```text
hardware_gain_db = 20 * log10(codec_dac_voltage / pa_voltage) + pa_gain
requested_volume_db = -50 + volume * 0.5  (volume > 0)
dac_db = requested_volume_db - hardware_gain_db
```

The StopWatch override added about 3.61 dB of attenuation relative to the
factory default. This app now explicitly uses 5.0 V / 3.3 V calibration,
matching the XiaoZhi reference and the factory HAL's library defaults.
ES8311 register quantization makes the actual change 3.5 dB:

| UI volume | Previous DAC register / gain | Factory-default register / gain |
| --- | --- | --- |
| 70 | 0xa1 / -15.0 dB | 0xa8 / -11.5 dB |
| 100 | 0xbf / 0.0 dB | 0xc6 / +3.5 dB |

This comparison establishes a software gain difference, not the physical
amplifier rail voltage. No digital PCM multiplier or new noise gate is applied.
The UI range and default remain unchanged. `Speaker gain applied` reads back
register 0x32 after successful volume application; readback failures are reported.

## Microphone capture gain

The ES8311 microphone capture gain is explicitly set to 0 dB (unity, no added
capture gain), replacing the previous 30 dB setting. This reduces both
user speech and acoustic echo in the microphone channel. Speaker gain retains
the factory-default calibration above, and software Ref PCM is unchanged.
The setting needs an acoustic A/B run to check echo peaks and user speech level.

## XiaoZhi board alignment

The current cloud-3A board interface retains 16 kHz but now uses the XiaoZhi
StopWatch BCLK-derived codec clock, 5 ms software reset, one mono duplex codec
and a 60 ms DMA buffer (six 160-frame descriptors). PMIC boost is explicitly
enabled, IOE pin10 controls the PA, and GPIO14 is not driven. Shared codec users
are counted so closing capture does not suspend playback, or vice versa.
RTSA G722, Mic/Ref packing, software preroll and USB rates remain as documented.
See [the detailed comparison](XIAOZHI_STOPWATCH_AUDIO_COMPARISON.md).

## Remaining static investigation

The reported intermittent crackle and low level are separate observations.
The gain correction addresses a confirmed attenuation difference; it does not
establish the cause of the crackle. In particular:

- Successful codec writes do not establish uninterrupted DMA playout.
- Software Ref underflows include ordinary idle periods and are not speaker
  DMA-underflow measurements.
- Full-scale samples can be valid signal peaks, and large adjacent-sample steps
  can be valid high-frequency content. Neither statistic alone proves distortion.

The cloud-3A path now uses native 16 kHz hardware capture and playback. The
previous 48 -> 16 kHz microphone, 16 -> 48 kHz playback and 48 -> 16 kHz
reference converters are removed from that path. The local-AEC fallback keeps
its original 48 kHz configuration. This removes app-level sampling-rate
conversion as a variable in the next cloud-3A acoustic test; it does not prove
that conversion caused the static.

The firmware reports bounded received-PCM and successful-speaker-write
statistics (`PCM input16k` and `PCM speaker16k`) every 30 seconds, alongside
the existing timing and queue counters.
`peak`, `mean_abs` and `dc` are signed-16-bit PCM units, not microphone or
acoustic loudness measurements; `rail_samples` counts -32768 and +32767.
`max_step` includes frame boundaries within each reporting window. Statistics
include only real supplied PCM, not I2S auto-clear silence during starvation.
The 48 kHz local-AEC fallback still counts playback resampling failures.

For a further hardware run, keep volume fixed and include the gain readback,
both PCM reports, and the playback timing window in the evidence. Confirm
`RTSA playback: 16 kHz mono -> 16000 Hz mono; resample=off`, and 16000 Hz in both
I2S RX/TX configuration logs. A synchronized
decoded-PCM capture and speaker recording, or a local known-signal A/B test,
is still needed to distinguish pre-existing signal noise, playout discontinuity
and the analog speaker path. No board was connected
during this comparison, so neither the acoustic improvement nor elimination
of the remaining static has been verified.
