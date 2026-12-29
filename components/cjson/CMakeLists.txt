# cJSON 1.7.18 (MIT) vendored as a local component. ESP-IDF 6.2 no longer
# ships the built-in "json" component that upstream m5-fmo-client relies on.
idf_component_register(SRCS "cJSON.c"
    INCLUDE_DIRS ".")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
