# SPDX-License-Identifier: Apache-2.0
# Configure once per build tree, including when an app directory appears/disappears.
get_filename_component(_pocket_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
file(GLOB _pocket_manifests CONFIGURE_DEPENDS "${_pocket_root}/main/apps/*/*/app.json")
# Detect source additions/removals without reconfiguring IDF for each code edit.
file(GLOB _pocket_sources CONFIGURE_DEPENDS "${_pocket_root}/main/apps/*/*/*.c")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${_pocket_manifests} "${_pocket_root}/main/apps/builtin_aliases.json" "${_pocket_root}/tools/app_catalog.py"
    "${_pocket_root}/main/apps/builtin.json" "${_pocket_root}/main/core/mp_icons.h")
find_package(Python3 COMPONENTS Interpreter REQUIRED)
execute_process(COMMAND "${Python3_EXECUTABLE}" "${_pocket_root}/tools/app_catalog.py"
    "${CMAKE_BINARY_DIR}/pocket_apps" RESULT_VARIABLE _catalog_result)
if(NOT _catalog_result EQUAL 0)
    message(FATAL_ERROR "Invalid Pocket application catalog")
endif()
include("${CMAKE_BINARY_DIR}/pocket_apps/sources.cmake")
