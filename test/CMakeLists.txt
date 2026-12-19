# Headless loader, Custom, click and selection tests. No window, theme or UI
# addon factory is linked here.
add_executable(testpreedittext testpreedittext.cpp)
target_link_libraries(testpreedittext Fcitx5::Core)
add_test(NAME testpreedittext COMMAND testpreedittext)

# The settings struct of the UI addon only. The X11 and Wayland public headers
# that classicui.h includes come from the module targets below.
add_executable(testclassicuiconfig testclassicuiconfig.cpp)
target_link_libraries(testclassicuiconfig
    Fcitx5::Config Fcitx5::Core
    PkgConfig::Cairo)
set(KEYHINT_BACKEND_LIBS)
if (ENABLE_X11)
    list(APPEND KEYHINT_BACKEND_LIBS Fcitx5::Module::XCB)
endif()
if (ENABLE_WAYLAND)
    list(APPEND KEYHINT_BACKEND_LIBS Fcitx5::Module::Wayland)
endif()
if (KEYHINT_BACKEND_LIBS)
    target_link_libraries(testclassicuiconfig ${KEYHINT_BACKEND_LIBS})
endif()
add_test(NAME testclassicuiconfig COMMAND testclassicuiconfig)

set(VIRTUALKEYBOARD_LAYOUT_TEST
    testkeyboardlayout
    testkeyboardmetadata
    testkeyboardclick
    testkeyboardcustom
    testkeyboardselection
    testkeyboardselectionevaluation
    testkeyboardconnection
    testkeyboarddata
    testkeyboardus
    testkeyboardfetch
    testkeyboardru
    testkeyboardko
    testkeyboardlanguagekeys
    testkeyboardpinyin
    testkeyboardchewing
    testkeyboardanthy
    testkeyboardanthydata
    testkeyboardmozc
    testkeyboardsymboldelivery
    testkeyboardrepeat)

# Link closure of the loader: the key classes it instantiates and the
# VirtualKeyboard/I18nKeyboard types those classes refer to.
set(VIRTUALKEYBOARD_LAYOUT_SRC
    ../src/virtualkeyboard.cpp
    ../src/virtualkeyboardanthy.cpp
    ../src/virtualkeyboardchewing.cpp
    ../src/virtualkeyboardhangul.cpp
    ../src/virtualkeyboardi18n.cpp
    ../src/virtualkeyboardmozc.cpp
    ../src/virtualkeyboardpinyin.cpp
    ../src/virtualkeyboardrussian.cpp
    ../src/virtualkeyboardus.cpp
    ../src/virtualkeygeneral.cpp
    ../src/keyrepeat.cpp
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

# Real InputWindow click routing with a headless ClassicUI host and mock IM.
add_executable(testinputwindowusage testinputwindowusage.cpp
    ../src/inputwindow.cpp ../src/theme.cpp ${VIRTUALKEYBOARD_LAYOUT_SRC})
target_link_libraries(testinputwindowusage virtualkeyboardlayout
    Fcitx5::Core Fcitx5::Config PkgConfig::Cairo PkgConfig::Pango
    PkgConfig::GdkPixbuf PkgConfig::GioUnix PkgConfig::JsonC
    ${FMT_TARGET} ${KEYHINT_BACKEND_LIBS})
target_compile_definitions(testinputwindowusage PRIVATE
    VIRTUALKEYBOARDUI_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/"
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
add_test(NAME testinputwindowusage COMMAND testinputwindowusage)

# The data, US, RU and KO tests read the layout JSON from the source tree,
# never from an installed prefix.
target_compile_definitions(testkeyboarddata PRIVATE
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
target_compile_definitions(testkeyboardus PRIVATE
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
target_compile_definitions(testkeyboardru PRIVATE
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
target_compile_definitions(testkeyboardko PRIVATE
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
# The language-key test also reads the bundled zh data from the source tree
# to check it against the strict constructor preconditions.
target_compile_definitions(testkeyboardlanguagekeys PRIVATE
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
# The Pinyin connection test reads the bundled zh_CN data from the source
# tree through the temporary PkgData environment.
target_compile_definitions(testkeyboardpinyin PRIVATE
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
# The Chewing connection test reads the bundled zh_TW data from the source
# tree through the temporary PkgData environment.
target_compile_definitions(testkeyboardchewing PRIVATE
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
# The Anthy data test reads the bundled ja data from the source tree through
# the temporary PkgData environment.
target_compile_definitions(testkeyboardanthydata PRIVATE
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
# The Anthy connection test reads the bundled ja data from the source tree
# through the temporary PkgData environment.
target_compile_definitions(testkeyboardanthy PRIVATE
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
# Verify that Mozc does not adopt the Anthy layout.
target_compile_definitions(testkeyboardmozc PRIVATE
    VIRTUALKEYBOARDUI_KEYBOARDS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../src/keyboards/")
# The fetch-bound cases fork with alarm(5); ctest must not wait forever if a
# read ever blocks, so the whole test is bounded here too.
set_tests_properties(testkeyboardus PROPERTIES TIMEOUT 30)
set_tests_properties(testkeyboardru PROPERTIES TIMEOUT 30)
set_tests_properties(testkeyboardko PROPERTIES TIMEOUT 30)
set_tests_properties(testkeyboardpinyin PROPERTIES TIMEOUT 30)
set_tests_properties(testkeyboardchewing PROPERTIES TIMEOUT 30)
# The Anthy data test builds every ja layer through the strict loader and a
# real VirtualKeyboard owner; bounded like the other IM connection tests.
set_tests_properties(testkeyboardanthydata PROPERTIES TIMEOUT 30)
# The Anthy connection test fetches and adopts all six real ja layers and
# forks with alarm(5) for its bounded case.
set_tests_properties(testkeyboardanthy PROPERTIES TIMEOUT 30)
set_tests_properties(testkeyboardmozc PROPERTIES TIMEOUT 30)
set_tests_properties(testkeyboardsymboldelivery PROPERTIES TIMEOUT 30)
# The key-repeat cases drive one-shot timers through a bounded exec(). Each
# case still bounds itself with alarm(5); this bounds the whole list, which is
# longer than one case because the stop paths repeat their fixture per request.
set_tests_properties(testkeyboardrepeat PROPERTIES TIMEOUT 90)
