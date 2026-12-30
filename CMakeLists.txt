cmake_minimum_required(VERSION 3.16)
set(MOSAICO_UTILS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../submodule/esp-mosaico-utils")
set(MOSAICO_BSP_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../submodule/esp-mosaico-bsp")
set(MOSAICO_ESP_IRIS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../submodule/esp-mosaico-utils/ESP-Iris")
if(NOT SDKCONFIG)
    set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
endif()
if(NOT SDKCONFIG_DEFAULTS)
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.application.defaults")
endif()
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/gsp_compiler.cmake")
list(APPEND EXTRA_COMPONENT_DIRS
    "${MOSAICO_ESP_IRIS_ROOT}/components/esp_iris"
    "${MOSAICO_BSP_ROOT}/components/mosaico_nand_storage"
    "${MOSAICO_BSP_ROOT}/components/mosaico_module_mgr"
    "${MOSAICO_BSP_ROOT}/components/mosaico_module_camera"
    "${MOSAICO_BSP_ROOT}/components/mosaico_module_interact"
    "${MOSAICO_UTILS_ROOT}/mosaico-tools/components/esp_mosaico_app_recovery"
    "${MOSAICO_UTILS_ROOT}/mosaico-tools/components/esp_mosaico_gsp_bundle"
    "${MOSAICO_UTILS_ROOT}/mosaico-tools/components/esp_mosaico_gsp_iris")
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/mosaico_idf_project.cmake")
project(ham_toolbox VERSION 1.0.0)
# libpng 1.6.59 defines _POSIX_SOURCE before newlib's headers; with the pinned
# ESP-IDF/Newlib combination that hides _mbstate_t and __FILE. Force the common
# type definitions first without modifying the managed component.
if(TARGET png_static)
    target_compile_options(png_static PRIVATE -include sys/_types.h)
    # ccache's direct mode misparses the extra forced include in this target.
    set_property(TARGET png_static PROPERTY C_COMPILER_LAUNCHER "")
    set_property(TARGET png_static PROPERTY RULE_LAUNCH_COMPILE "")
endif()
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/system_update.cmake")
