idf_component_register(
    SRCS "ham_morse.c" "ham_sat.c" "ham_sat_catalog.c" "ham_shortwave.c" "ham_exam.c"
        "ham_util.c" "ham_tle_data.c" "ham_fmo.c" "sstv_decoder.c" "sstv_encoder.c"
    INCLUDE_DIRS "include" "."
    REQUIRES cjson
    EMBED_FILES
        "data/exam_a.dat"
        "data/exam_b.dat"
        "data/exam_c.dat"
        "data/satellites.bin")
