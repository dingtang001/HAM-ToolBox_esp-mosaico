cmake_minimum_required(VERSION 3.20)
project(ham_backend LANGUAGES C)

if(NOT ESP_GSP_COMPONENT_DIR AND DEFINED ENV{ESP_GSP_COMPONENT_DIR})
    set(ESP_GSP_COMPONENT_DIR "$ENV{ESP_GSP_COMPONENT_DIR}")
endif()
if(NOT ESP_GSP_COMPONENT_DIR)
    foreach(candidate IN ITEMS
            "${CMAKE_CURRENT_LIST_DIR}/../../../managed_components/espressif__esp-gsp")
        get_filename_component(candidate "${candidate}" ABSOLUTE)
        if(EXISTS "${candidate}/tools/sim_bridge/CMakeLists.txt")
            set(ESP_GSP_COMPONENT_DIR "${candidate}")
            break()
        endif()
    endforeach()
endif()
if(NOT EXISTS "${ESP_GSP_COMPONENT_DIR}/tools/sim_bridge/CMakeLists.txt")
    message(FATAL_ERROR "Install espressif/esp-gsp first, or set ESP_GSP_COMPONENT_DIR")
endif()

add_subdirectory("${ESP_GSP_COMPONENT_DIR}/tools/sim_bridge" sim_bridge)
gsp_add_backend(ham_backend
    SOURCES ../app_ham.c ../fmo_china_map.c platform_pc.c
        ../../app_core/ham_morse.c ../../app_core/ham_sat.c ../../app_core/ham_sat_catalog.c
        ../../app_core/ham_shortwave.c ../../app_core/ham_exam.c
        ../../app_core/ham_util.c ../../app_core/ham_tle_data.c ../../app_core/ham_fmo.c
        ../../app_core/sstv_decoder.c ../../app_core/sstv_encoder.c
        ../../cjson/cJSON.c
    INCLUDE_DIRECTORIES ../include ../../app_core ../../app_core/include ../../app_media/include ../../cjson
    SCENES ../ui/main.json)
foreach(ham_target IN ITEMS ham_backend ham_backend_module)
    if(TARGET ${ham_target})
        target_compile_definitions(${ham_target} PRIVATE
            HAM_EXAM_DATA_DIR="${CMAKE_CURRENT_LIST_DIR}/../../app_core/data"
            HAM_SAT_DATA_FILE="${CMAKE_CURRENT_LIST_DIR}/../../app_core/data/satellites.bin")
        if(NOT WIN32 OR MINGW)
            target_link_libraries(${ham_target} PRIVATE m)
        endif()
    endif()
endforeach()
