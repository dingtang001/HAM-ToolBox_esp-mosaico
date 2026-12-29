# app_core

Portable C logic shared by device and host simulator:

- ham_morse: International Morse table, text encoder and 5 ms-frame Goertzel CW
  streaming decoder with adaptive dot/dash classification;
- ham_sat_catalog / ham_tle_data: compact HSAT catalog binding, name/NORAD search
  and simplified J2/Kepler position/pass prediction;
- ham_shortwave: amateur HF bands, solar elevation and day/night score;
- ham_exam: embedded compact A/B/C bank parser with caller-owned question copy;
- sstv_decoder / sstv_encoder: Robot36 320x240 RGB565 portable DSP;
- ham_fmo: cJSON protocol parser/builders compatible with FMO companion;
- ham_util: city presets and settings bounds.

No module owns hardware or UI state. SSTV attribution is in
SSTV_ATTRIBUTION.md. Host and device tests compile these files without FreeRTOS.
