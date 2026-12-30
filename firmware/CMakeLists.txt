# Copyright (c) 2026 SDGOODS. SPDX-License-Identifier: Apache-2.0
# Modified by Sugarat: a named, version-pinned product application.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Keep the installed project ID stable for upgrades, saved data and slot covers.
project(LumaVoice)

# Display name for the app registry, pairing certificate and About panel.
set(SUGARAT_APP_DISPLAY_NAME "Sugarat Live")
foreach(app_component IN ITEMS main sdgoods_launcher)
    idf_component_get_property(app_target ${app_component} COMPONENT_LIB)
    target_compile_definitions(${app_target} PRIVATE "SUGARAT_APP_DISPLAY_NAME=\"${SUGARAT_APP_DISPLAY_NAME}\"")
endforeach()

idf_build_get_property(sugarat_python PYTHON)
idf_build_get_property(sugarat_version PROJECT_VER)
add_custom_target(sugarat_check ALL
    COMMAND "${sugarat_python}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_build.py"
            "${CMAKE_BINARY_DIR}" "${PROJECT_NAME}" "${sugarat_version}" --static
    DEPENDS gen_project_binary
    VERBATIM)
