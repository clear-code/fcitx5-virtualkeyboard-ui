# Tests for the JSON keyboard layout loader. They only use KeyboardLayout and
# the key classes, so no window, theme or addon factory is linked here.
set(VIRTUALKEYBOARD_LAYOUT_TEST
    testkeyboardlayout
    testkeyboardmetadata
    testkeyboardclick
    testkeyboardcustom)

# Link closure of the loader: the key classes it instantiates and the
# VirtualKeyboard/I18nKeyboard types those classes refer to.
set(VIRTUALKEYBOARD_LAYOUT_SRC
    ../src/virtualkeyboard.cpp
    ../src/virtualkeyboardanthy.cpp
    ../src/virtualkeyboardchewing.cpp
    ../src/virtualkeyboardhangul.cpp
    ../src/virtualkeyboardi18n.cpp
    ../src/virtualkeyboardpinyin.cpp
    ../src/virtualkeyboardrussian.cpp
    ../src/virtualkeyboardus.cpp
    ../src/virtualkeygeneral.cpp
    testkeyboardutils.cpp)

foreach(TESTCASE ${VIRTUALKEYBOARD_LAYOUT_TEST})
    add_executable(${TESTCASE} ${TESTCASE}.cpp ${VIRTUALKEYBOARD_LAYOUT_SRC})
    target_link_libraries(${TESTCASE}
        virtualkeyboardlayout
        Fcitx5::Core Fcitx5::Utils
        PkgConfig::Cairo PkgConfig::Pango
        PkgConfig::GdkPixbuf PkgConfig::GioUnix
        PkgConfig::JsonC
        ${FMT_TARGET})
    target_include_directories(${TESTCASE} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    # Fixture files are read from this source directory, not from an installed
    # prefix.
    target_compile_definitions(${TESTCASE} PRIVATE
        VIRTUALKEYBOARDUI_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/")
    add_test(NAME ${TESTCASE} COMMAND ${TESTCASE})
endforeach()

# This helper test needs no key classes, window, addon factory or JSON parser.
add_executable(testkeyboardselection testkeyboardselection.cpp)
target_link_libraries(testkeyboardselection PRIVATE virtualkeyboardlayout)
add_test(NAME testkeyboardselection COMMAND testkeyboardselection)
