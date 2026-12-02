# Limit definitions exported by the final MODULE, not by its static inputs.
# Keep this compatible with the project's CMake 3.6 minimum.
function(virtualkeyboardui_limit_exports target export_map)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(STATUS "virtualkeyboardui: export allowlist not applied on ${CMAKE_SYSTEM_NAME}")
        return()
    endif()

    get_filename_component(_export_map "${export_map}" ABSOLUTE)
    # LINK_FLAGS is a shell command fragment. Preserve quotes around paths
    # containing spaces, both in the probe and in the actual MODULE link.
    set(_export_flag "-Wl,--version-script=\"${_export_map}\"")
    set(_check_dir "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/virtualkeyboardui-export-check")
    file(MAKE_DIRECTORY "${_check_dir}")
    file(WRITE "${_check_dir}/probe.cpp"
        "extern \"C\" void *fcitx_addon_factory_instance() { return 0; }\nint main() { return fcitx_addon_factory_instance() != 0; }\n")

    # Force a link even if a cross toolchain normally checks static libraries.
    # Function scope restores the probe settings. Preserve the toolchain's
    # existing flags, and do not change CMAKE_REQUIRED_* or run an executable.
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} ${_export_flag}")
    try_compile(_virtualkeyboardui_export_link_ok
        "${_check_dir}/build" "${_check_dir}/probe.cpp"
        OUTPUT_VARIABLE _export_check_output)
    file(WRITE "${_check_dir}/output.log" "${_export_check_output}")
    if(NOT _virtualkeyboardui_export_link_ok)
        message(FATAL_ERROR
            "virtualkeyboardui requires a linker supporting the export allowlist on Linux. "
            "The version-script link check failed; see ${_check_dir}/output.log\n"
            "${_export_check_output}")
    endif()

    set_property(TARGET ${target} APPEND_STRING PROPERTY LINK_FLAGS " ${_export_flag}")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${_export_map}")
    message(STATUS "virtualkeyboardui: export allowlist link check passed; exporting only fcitx_addon_factory_instance")
endfunction()
