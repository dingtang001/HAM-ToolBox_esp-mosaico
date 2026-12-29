# Embedded data

exam_a.dat, exam_b.dat, and exam_c.dat are UTF-8 tab-separated exports of the
HAM一点通 database (bank_version 20250728, bank_rev 20250809). Counts are
683 / 1143 / 1282 questions. The upstream HAM一点通 metadata attributes the
question content to CRAC and marks the compilation CC BY-NC-SA 4.0
(non-commercial). The latest official bank always takes precedence for exams.

satellites.bin is a compact HSAT v1 catalog generated from the CelesTrak
GROUP=active CSV snapshot of 2026-12-29 UTC (17,015 records). Each 64-byte
record stores NORAD id, epoch, mean motion, eccentricity, inclination, RAAN,
argument of perigee, mean anomaly and a 28-byte name.

Reproduce both data sets with tools/import_exam_sqlite.py and
tools/import_satellite_catalog.py.
