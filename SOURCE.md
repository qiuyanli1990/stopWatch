# StopWatch application provenance

This project ports the Mosaico MyBot application to M5Stack StopWatch C152.
The MyBot source baseline is development commit
`f97c0421f3178a4a6a39b0bf6787c6123e7dd60b` (v3 UI, brightness and battery status).

The application retains the reference Wi-Fi scan/connect/reconnect behavior,
MyBot pairing and binding, automatic conversation startup, RTSA/G722 sessions,
bulb state animation, latest transcripts, volume and brightness.
The board backend, battery sampler, 466×466 circular layout and ESP-IDF build
configuration are adapted for StopWatch. Its hardware initialization is based
on M5Stack's official M5StopWatch-UserDemo commit
`81099c784991dc77f522de1a5bf62ec5de9ae0b5` (MIT).

ESP-IDF is pinned to 5.5.4 / `735507283d5b2f9fb363a1901172dbd9e847945d`.
The target is ESP32-S3, using Xtensa, 16 MB flash and 8 MB octal PSRAM.

See [THIRD_PARTY.md](THIRD_PARTY.md) for pinned dependencies and licenses,
and [board configuration](docs/STOPWATCH_BOARD_PORT.md) for official sources
and peripheral mappings. Builds and host tests use placeholder credentials;
they do not establish a live authenticated MyBot conversation.
