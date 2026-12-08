# M5Stack StopWatch C152 board configuration

Primary sources:

- [Official StopWatch documentation](https://docs.m5stack.com/en/core/StopWatch)
- [Official factory firmware](https://github.com/m5stack/M5StopWatch-UserDemo/tree/81099c784991dc77f522de1a5bf62ec5de9ae0b5/main/hal)
- [Display initialization](https://github.com/m5stack/M5StopWatch-UserDemo/blob/81099c784991dc77f522de1a5bf62ec5de9ae0b5/main/hal/hal_display.cpp)
- [Audio initialization](https://github.com/m5stack/M5StopWatch-UserDemo/blob/81099c784991dc77f522de1a5bf62ec5de9ae0b5/main/hal/hal_audio.cpp)

The board has **ESP32-S3R8**, 16 MB flash and 8 MB octal PSRAM. The official
factory firmware uses ESP-IDF 5.5.4; this project pins the same version.
The attached board was independently identified as ESP32-S3 by esptool.

| Peripheral | Configuration |
| --- | --- |
| Shared I2C0 | SDA GPIO47, SCL GPIO48 |
| CO5300 round AMOLED | 466×466 RGB565, QSPI SPI2 |
| QSPI pins | CLK40, D0 41, D1 42, D2 46, D3 45, CS39; TE38 |
| Display window | x offset 6, y offset 0, 40 MHz transfer |
| CST820B touch | I2C 0x15, IRQ13; polled by LVGL |
| ES8311 | I2C 0x18 (codec API address 0x30) |
| I2S0 | MCLK18, BCLK17, WS15, DIN16, DOUT21 |
| Physical conversation button | Yellow button A GPIO2, active low |
| Blue button B | GPIO1; reserved |
| Speaker PA | M5IOE1 pin10; codec PA pin is NC, GPIO14 is not driven |
| Codec power | M5IOE1 pin3 |
| Display rail / reset | M5IOE1 pin8 / pin5 |
| Touch reset | M5IOE1 pin4 |
| M5IOE1 | I2C 0x4F, fallback 0x6F |
| Battery / power | M5PM1 native I2C driver; VBAT, VIN and charge-status GPIO2 |

`main/board_port.c` implements the native ESP-IDF display, touch, I2S and key
backend. `main/board_power.cpp` uses M5PM1 1.0.6 and M5IOE1 1.0.8 with the
factory power/reset sequence with the XiaoZhi audio alignment described below.
Power-on retries are bounded. The PMIC watchdog
is disabled as in the factory application; charge-current programming is left
at its existing value. Brightness uses CO5300's display brightness command and
retains the application's NVS persistence.

With cloud 3A enabled, the ES8311 ADC/DAC and shared I2S clocks run at 16 kHz.
RTSA decoded PCM is played directly and successful speaker writes provide the
software playback reference. One shared mono duplex codec uses BCLK-derived
internal clock (`use_mclk=false`), with an explicit 5 ms software reset before
initialization. The firmware captures the mono microphone at 0 dB gain and
interleaves `[microphone, playback_reference]` for RTSA without any sampling-rate
conversion in this path. Six 160-frame DMA descriptors retain 60 ms of buffering.
Capture/playback references keep the codec open until both users release it.
PMIC boost is explicitly enabled and IOE pin10 controls the PA; GPIO14 is not
driven, matching the XiaoZhi StopWatch board configuration. IOE communication
runs at 100 kHz. The local-AEC fallback retains 48 kHz stereo hardware capture
and separate codec instances. USB UAC + CDC uses the ESP32-S3 full-speed
peripheral; its independent microphone consumer converts to the USB interface's
48 kHz format without changing the hardware clocks.

The battery percentage is a voltage estimate, using the factory mapping
3300–4200 mV → 0–100%. Charge indication requires VIN > 4000 mV and active-low
CHG_STAT. M5PM1 is not a BQ27220 fuel gauge, so no full-charge flag is invented.
Read failures show unavailable status.

`main/ui.c` retains the Mosaico v3 palette, bulb animations, session controls,
Wi-Fi selection/password flow, captions, volume and brightness callbacks.
Its 466×466 layout places controls within the round panel; the 480×480 reference
layout remains available for host comparison.

Validation distinguishes firmware compilation and host rendering from device
validation. Panel orientation, touch coordinates, actual audio/AEC quality,
battery measurements and authenticated MyBot sessions require a running board.

## Rendered previews

These images come from the production LVGL UI running in the host test renderer.
Pixels outside the physical circle are masked in black.

![Conversation states](images/stopwatch-states.png)
![Pairing and Wi-Fi pages](images/stopwatch-pages.png)
![Brightness and battery status](images/stopwatch-controls.png)

## Validation on 2026-11-23

- ESP-IDF 5.5.4 / Xtensa ESP32-S3 firmware and bootloader build successfully.
- esptool image inspection confirms chip ID 9 (ESP32-S3), DIO 80 MHz, 16 MB.
- Flash metadata uses bootloader offset 0x0, partitions 0x8000, application 0x10000.
- AEC/capture host tests pass with ASan/UBSan in normal and bypass modes.
- Production UI tests pass for both 480×480 reference and 466×466 circular layouts,
  including visible-control circle bounds, Wi-Fi/password flows, pairing,
  conversation state, transcripts, volume, brightness and extended rendering.
- Power-service tests cover board read errors/recovery and brightness persistence.
- The environment cannot open `/dev/cu.usbmodem1301` (`Operation not permitted`);
  no hardware flash or live cloud session was performed here.
