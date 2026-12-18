cmake_minimum_required(VERSION 3.16)

project(EMStudio LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Windows resource compiler (embeds app icon + DPI manifest into the .exe)
if(WIN32 AND NOT CMAKE_RC_COMPILER)
    find_program(CMAKE_RC_COMPILER NAMES windres windres.exe
        HINTS "C:/Qt/Tools/mingw810_64/bin" ENV PATH)
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

add_definitions(-DQT_DISABLE_DEPRECATED_BEFORE=0x060000)

# Coverage support (matching QMake coverage.pri)
# Enable by default - can be disabled with -DEMSTUDIO_ENABLE_COVERAGE=OFF
option(EMSTUDIO_ENABLE_COVERAGE "Enable code coverage instrumentation (GCC/MinGW)" ON)

if(EMSTUDIO_ENABLE_COVERAGE)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        add_compile_options(-O0 -g --coverage -fprofile-abs-path)
        add_link_options(--coverage)
        add_compile_definitions(COVERAGE_BUILD)
        message(STATUS "Coverage instrumentation enabled")
    endif()
endif()

# Local Windows default only — CI / Linux use CMAKE_PREFIX_PATH / Qt5_DIR from the env.
if(WIN32 AND NOT Qt5_DIR AND EXISTS "C:/Qt/5.15.2/mingw81_64/lib/cmake/Qt5")
    set(Qt5_DIR "C:/Qt/5.15.2/mingw81_64/lib/cmake/Qt5")
endif()

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets Xml Charts Network)

# -----------------------------------------------------------------------------
# Versioning (как в .pro)
# -----------------------------------------------------------------------------

set(EMSTUDIO_MAJOR 1)
set(EMSTUDIO_TAG "v${EMSTUDIO_MAJOR}.0")
set(EMSTUDIO_MINOR 0)

find_package(Git QUIET)

if(GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} rev-parse -q --verify refs/tags/${EMSTUDIO_TAG}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        RESULT_VARIABLE HAS_TAG
        OUTPUT_QUIET ERROR_QUIET
    )

    if(HAS_TAG EQUAL 0)
        execute_process(
            COMMAND ${GIT_EXECUTABLE} rev-list --count ${EMSTUDIO_TAG}..HEAD
            OUTPUT_VARIABLE EMSTUDIO_MINOR
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
    else()
        execute_process(
            COMMAND ${GIT_EXECUTABLE} rev-list --count HEAD
            OUTPUT_VARIABLE EMSTUDIO_MINOR
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
    endif()

    execute_process(
        COMMAND ${GIT_EXECUTABLE} log -1 --format=%cd --date=format:%Y-%m-%dT%H:%M:%S
        OUTPUT_VARIABLE EMSTUDIO_GIT_DATE
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
endif()

set(EMSTUDIO_VERSION "${EMSTUDIO_MAJOR}.${EMSTUDIO_MINOR}")

message(STATUS "EMStudio version: ${EMSTUDIO_VERSION}")

# -----------------------------------------------------------------------------
# Include paths
# -----------------------------------------------------------------------------

include_directories(
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/extension
    ${CMAKE_SOURCE_DIR}/QtPropertyBrowser
)

# -----------------------------------------------------------------------------
# Required ROOM (EmModel Output → .emmodel.room). Fails configure if missing.
# -----------------------------------------------------------------------------

include("${CMAKE_SOURCE_DIR}/cmake/OptionalRoom.cmake")
if(NOT EMSTUDIO_HAS_ROOM)
    message(FATAL_ERROR "EMSTUDIO_HAS_ROOM is OFF after OptionalRoom.cmake")
endif()

# -----------------------------------------------------------------------------
# Sources
# -----------------------------------------------------------------------------

set(SOURCES
    src/main.cpp

    src/headless.cpp
    src/wslHelper.cpp
    src/toolautodetect.cpp
    src/about.cpp
    src/tips.cpp
    src/keywordseditor.cpp
    src/addsettingdialog.cpp
    src/convertloosemodel.cpp
    src/sidebysidediff.cpp
    src/keybindingsdialog.cpp
    src/navigationstyle.cpp
    src/emmodelwriter.cpp
    src/outputEmModel.cpp

    QtPropertyBrowser/qtbuttonpropertybrowser.cpp
    QtPropertyBrowser/qteditorfactory.cpp
    QtPropertyBrowser/qtgroupboxpropertybrowser.cpp
    QtPropertyBrowser/qtpropertybrowser.cpp
    QtPropertyBrowser/qtpropertybrowserutils.cpp
    QtPropertyBrowser/qtpropertymanager.cpp
    QtPropertyBrowser/qttreepropertybrowser.cpp
    QtPropertyBrowser/qtvariantproperty.cpp

    src/dielectric.cpp
    extension/fileedit.cpp
    extension/fileeditfactory.cpp
    extension/filepathmanager.cpp
    extension/qlineeditd2.cpp
    extension/variantfactory.cpp
    extension/variantmanager.cpp

    src/finddialog.cpp
    src/gdsreader.cpp
    src/layoutfile.cpp
    src/gdslayout.cpp
    src/layoutview.cpp
    src/layoutlayerpanel.cpp
    src/emmarkup.cpp
    src/emmarkuppanel.cpp
    src/emexport.cpp
    src/sanitycheck.cpp
    src/resultscalculator.cpp
    src/exprparser.cpp
    src/layer.cpp
    src/mainwindow.cpp
    src/elmerThermalUi.cpp
    src/material.cpp
    src/preferences.cpp

    src/pythonToEditor.cpp
    src/pythonToStudio.cpp
    src/pythoneditor.cpp
    src/pythonparser.cpp
    src/pythonsyntaxhighlighter.cpp

    src/runOpenEms.cpp
    src/runPalace.cpp

    src/substrate.cpp
    src/substrateview.cpp
    src/stackupexpr.cpp
    src/stackupeditor.cpp
    src/verification.cpp
    src/xmlreader.cpp
    src/touchstone.cpp
    src/smithchartwidget.cpp
    src/assistantchatpanel.cpp
    src/assistantmcp.cpp
    src/assistantagent.cpp
    src/assistantpromptblob.cpp
    src/securestore.cpp
    src/resultsviewer.cpp
)

set(HEADERS
    src/wslHelper.h
    src/toolautodetect.h
    src/about.h
    src/keywordseditor.h
    src/addsettingdialog.h
    src/sidebysidediff.h
    src/keybindingsdialog.h
    src/navigationstyle.h

    QtPropertyBrowser/qtbuttonpropertybrowser.h
    QtPropertyBrowser/qteditorfactory.h
    QtPropertyBrowser/qtgroupboxpropertybrowser.h
    QtPropertyBrowser/qtpropertybrowser.h
    QtPropertyBrowser/qtpropertybrowserutils_p.h
    QtPropertyBrowser/qtpropertymanager.h
    QtPropertyBrowser/qttreepropertybrowser.h
    QtPropertyBrowser/qtvariantproperty.h
    QtPropertyBrowser/SciDoubleSpinBox.h

    src/dielectric.h
    extension/fileedit.h
    extension/fileeditfactory.h
    extension/filepathmanager.h
    extension/qlineeditd2.h
    extension/variantfactory.h
    extension/variantmanager.h

    src/finddialog.h
    src/layer.h
    src/mainwindow.h
    src/material.h
    src/preferences.h
    src/pythoneditor.h
    src/pythonparser.h
    src/pythonsyntaxhighlighter.h
    src/substrate.h
    src/substrateview.h
    src/gdslayout.h
    src/layoutview.h
    src/layoutlayerpanel.h
    src/emmarkup.h
    src/emmarkuppanel.h
    src/emexport.h
    src/sanitycheck.h
    src/appsettings.h
    src/resultscalculator.h
    src/exprparser.h
    src/stackupexpr.h
    src/stackupeditor.h
    src/touchstone.h
    src/smithchartwidget.h
    src/assistantchatpanel.h
    src/assistantmcp.h
    src/assistantagent.h
    src/assistantpromptblob.h
    src/securestore.h
    src/resultsviewer.h
    src/emmodelwriter.h
)

set(FORMS
    src/about.ui
    src/mainwindow.ui
    src/preferences.ui
)

set(RESOURCES
    icons.qrc
)

if(WIN32)
    enable_language(RC)
    # windres resolves ICON/manifest paths relative to cwd; force source tree includes
    set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} -I\"${CMAKE_SOURCE_DIR}\"")
    set(APP_ICON "${CMAKE_SOURCE_DIR}/appicon.rc")
endif()

# -----------------------------------------------------------------------------
# Target
# -----------------------------------------------------------------------------

add_executable(EMStudio WIN32
    ${SOURCES}
    ${HEADERS}
    ${FORMS}
    ${RESOURCES}
    ${APP_ICON}
)

target_compile_definitions(EMStudio PRIVATE
    EMSTUDIO_VERSION_STR="${EMSTUDIO_VERSION}"
    EMSTUDIO_MAJOR=${EMSTUDIO_MAJOR}
    EMSTUDIO_GIT_DATE_STR="${EMSTUDIO_GIT_DATE}"
)

if(EMSTUDIO_HAS_ROOM)
    target_compile_definitions(EMStudio PRIVATE EMSTUDIO_HAS_ROOM=1)
    target_include_directories(EMStudio PRIVATE
        "${EMSTUDIO_ROOM_SOURCE_DIR}/src"
        "${EMSTUDIO_ROOM_SOURCE_DIR}/utils"
        "${CMAKE_BINARY_DIR}/_deps/commondb-build/generated"
    )
    target_link_libraries(EMStudio PRIVATE ROOM::room)
    if(TARGET ROOM::room_utils)
        target_link_libraries(EMStudio PRIVATE ROOM::room_utils)
    endif()
endif()

target_link_libraries(EMStudio PRIVATE
    Qt5::Core
    Qt5::Gui
    Qt5::Widgets
    Qt5::Xml
    Qt5::Charts
    Qt5::Network
)

if(WIN32)
    target_link_libraries(EMStudio PRIVATE crypt32)
endif()

# -----------------------------------------------------------------------------
# Post-build copy (как в qmake)
# -----------------------------------------------------------------------------

# Local builds: copy runtime assets + the source qt.conf (HiDPI only).
# Do NOT ship a relative Plugins=plugins override or a full plugins/ tree here —
# those belong exclusively in packaged/deployed bundles (see CI staging).
add_custom_command(TARGET EMStudio POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E echo "Copy scripts/ and keywords/"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/scripts"
        "$<TARGET_FILE_DIR:EMStudio>/scripts"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/keywords"
        "$<TARGET_FILE_DIR:EMStudio>/keywords"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:EMStudio>/icons"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/icons/logo.png"
        "$<TARGET_FILE_DIR:EMStudio>/icons/logo.png"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/appicon.ico"
        "$<TARGET_FILE_DIR:EMStudio>/appicon.ico"
    COMMAND ${CMAKE_COMMAND} -E copy
        "${CMAKE_SOURCE_DIR}/qt.conf"
        "$<TARGET_FILE_DIR:EMStudio>/qt.conf"
)

option(EMSTUDIO_BUILD_TESTS "Build EMStudio tests" ON)

if(EMSTUDIO_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()