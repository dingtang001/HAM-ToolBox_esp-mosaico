# app_media

Device-only service layer. It owns:

- Wi-Fi STA connection from Vibe Mode shared credentials, reconnect, SNTP and
  Open-Meteo refresh;
- CelesTrak active GP download filtered by the embedded amateur/imaging allowlist,
  compact HSAT v2 catalog writing on shared NAND, daily NVS bookkeeping and PSRAM
  catalog binding;
- ARISS SSTV schedule polling with announcement-to-end temporary favorites;
- online stream playback through esp_audio_simple_player and ES8311;
- 16 kHz CW tone generation and Goertzel microphone decoding;
- 8 kHz Robot36 SSTV receive/transmit with the ES8311 codec;
- FMO companion-compatible /events and /ws WebSockets;
- optional NMEA UART (RMC/GGA) and BMI270 directional fling detection.

Public control calls are non-blocking queue posts or snapshot copies. One mutex
protects shared media state. Radio, CW and SSTV share the ES8311, so the worker
stops the previous audio owner before starting another. The optional NMEA UART
is disabled by default and configured through menuconfig.

Wi-Fi credentials are written only to the Wi-Fi driver with RAM storage and are
never logged or persisted by this component. NAND mounts through
mosaico_nand_storage, is never auto-formatted, and reclaim runs after committed
catalog changes. The compact NAND catalog file is the single source of truth.
