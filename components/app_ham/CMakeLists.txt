idf_component_register(SRCS "app_ham.c" "fmo_china_map.c"
    INCLUDE_DIRS "include"
    REQUIRES esp-gsp app_core app_media esp_timer nvs_flash log esp_iris
    PRIV_REQUIRES app_display)

include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/gsp_bundle.cmake")

set(gsp_bundle_symbol bundle)
gsp_add_bundle(${COMPONENT_LIB}
    SCENES "ui/main.json"
    PIXEL_FORMAT rgb565
    DEPLOYABLE
    SYMBOL ${gsp_bundle_symbol}
    DYNAMIC_FONT "ui/fonts/NotoSansSC-Bold.otf")

set(gsp_bundle_dir "${CMAKE_CURRENT_BINARY_DIR}/gsp_gen_${gsp_bundle_symbol}")
set(gsp_bundle_path "${gsp_bundle_dir}/${gsp_bundle_symbol}.gspb")
set(gsp_embed_source "${gsp_bundle_dir}/${gsp_bundle_symbol}_embed.S")
if(CMAKE_HOST_WIN32)
    idf_build_get_property(build_python PYTHON)
    set(depfile_normalizer "${MOSAICO_UTILS_ROOT}/mosaico-tools/tools/normalize_gsp_depfile.py")
    if(EXISTS "${gsp_bundle_dir}/${gsp_bundle_symbol}.d")
        execute_process(COMMAND "${build_python}" "${depfile_normalizer}"
            "${gsp_bundle_dir}/${gsp_bundle_symbol}.d"
            --repair-ninja-cache "${CMAKE_BINARY_DIR}")
        add_custom_command(OUTPUT "${gsp_bundle_path}" APPEND
            COMMAND "${build_python}" "${depfile_normalizer}"
                "${gsp_bundle_dir}/${gsp_bundle_symbol}.d"
            DEPENDS "${depfile_normalizer}" VERBATIM)
    endif()
endif()
if(NOT EXISTS "${gsp_embed_source}")
    message(FATAL_ERROR "ESP-GSP did not generate ${gsp_embed_source}")
endif()
set_source_files_properties("${gsp_embed_source}" PROPERTIES HEADER_FILE_ONLY TRUE)
partition_table_get_partition_info(ui_apps_size "--partition-name ui_apps" "size")
idf_build_get_property(build_python PYTHON)
set(ui_apps_image "${CMAKE_BINARY_DIR}/ui_apps.bin")
set(ui_apps_packer "${MOSAICO_UTILS_ROOT}/mosaico-tools/tools/pack_gsp_partition.py")
add_custom_command(
    OUTPUT "${ui_apps_image}"
    COMMAND "${build_python}" "${ui_apps_packer}" --bundle "${gsp_bundle_path}"
        --output "${ui_apps_image}" --max-size "${ui_apps_size}"
    DEPENDS "${gsp_bundle_path}" "${ui_apps_packer}"
    COMMENT "Packing deployable GSPB into ui_apps.bin"
    VERBATIM)
add_custom_target(gsp-ui-apps-image ALL DEPENDS "${ui_apps_image}")
set_property(GLOBAL PROPERTY MOSAICO_SYSTEM_UPDATE_UI_APPS_IMAGE "${ui_apps_image}")
set_property(GLOBAL PROPERTY MOSAICO_SYSTEM_UPDATE_UI_APPS_TARGET gsp-ui-apps-image)
