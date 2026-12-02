# Required ROOM link for EmModel (.emmodel.room) publish (Output → Create).
# All EMStudio builds (local + CI) must link ROOM. Point at a checkout with
# -DEMSTUDIO_ROOM_SOURCE_DIR=…/Room or place Room/CommonDB next to EMStudio.

set(EMSTUDIO_ROOM_SOURCE_DIR "" CACHE PATH
    "ROOM checkout (IHP-GmbH/Room; formerly CommonDB) — required")

# Auto-detect: Room (current name) or legacy CommonDB checkout next to EMStudio /
# under Documents. Explicit -DEMSTUDIO_ROOM_SOURCE_DIR=… always wins.
if(NOT EMSTUDIO_ROOM_SOURCE_DIR)
    set(_emstudio_room_candidates
        "${CMAKE_SOURCE_DIR}/../Room"
        "${CMAKE_SOURCE_DIR}/../CommonDB")
    if(DEFINED ENV{USERPROFILE})
        list(APPEND _emstudio_room_candidates
            "$ENV{USERPROFILE}/Documents/Room"
            "$ENV{USERPROFILE}/Documents/CommonDB")
    endif()
    if(DEFINED ENV{HOME})
        list(APPEND _emstudio_room_candidates
            "$ENV{HOME}/Documents/Room"
            "$ENV{HOME}/Documents/CommonDB")
    endif()
    foreach(_cand IN LISTS _emstudio_room_candidates)
        if(EXISTS "${_cand}/CMakeLists.txt")
            set(EMSTUDIO_ROOM_SOURCE_DIR "${_cand}")
            break()
        endif()
    endforeach()
    unset(_emstudio_room_candidates)
    unset(_cand)
endif()

set(EMSTUDIO_HAS_ROOM OFF)

if(EMSTUDIO_ROOM_SOURCE_DIR AND EXISTS "${EMSTUDIO_ROOM_SOURCE_DIR}/CMakeLists.txt")
    message(STATUS "EMStudio: enabling ROOM from ${EMSTUDIO_ROOM_SOURCE_DIR}")

    # Prefer an existing Cap'n Proto prefix (LibMan or CommonDB) to avoid a long bootstrap.
    if(NOT DEFINED CAPNP_ROOT OR CAPNP_ROOT STREQUAL "")
        if(EXISTS "${CMAKE_SOURCE_DIR}/../LibMan/capnp-install/include/capnp/message.h")
            set(CAPNP_ROOT "${CMAKE_SOURCE_DIR}/../LibMan/capnp-install"
                CACHE PATH "Cap'n Proto install prefix" FORCE)
        elseif(EXISTS "${EMSTUDIO_ROOM_SOURCE_DIR}/third_party/capnp-install/include/capnp/message.h")
            set(CAPNP_ROOT "${EMSTUDIO_ROOM_SOURCE_DIR}/third_party/capnp-install"
                CACHE PATH "Cap'n Proto install prefix" FORCE)
        elseif(EXISTS "${EMSTUDIO_ROOM_SOURCE_DIR}/capnp-install/include/capnp/message.h")
            set(CAPNP_ROOT "${EMSTUDIO_ROOM_SOURCE_DIR}/capnp-install"
                CACHE PATH "Cap'n Proto install prefix" FORCE)
        endif()
    endif()

    set(ROOM_BOOTSTRAP_CAPNP ON CACHE BOOL "Bootstrap Cap'n Proto if missing" FORCE)
    set(ROOM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ROOM_BUILD_OAS_TESTS OFF CACHE BOOL "" FORCE)
    set(ROOM_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ROOM_BUILD_XSCHEM_TCL OFF CACHE BOOL "" FORCE)

    add_subdirectory("${EMSTUDIO_ROOM_SOURCE_DIR}"
                     "${CMAKE_BINARY_DIR}/_deps/commondb-build" EXCLUDE_FROM_ALL)

    if(TARGET room)
        set(EMSTUDIO_HAS_ROOM ON)
        if(NOT TARGET ROOM::room)
            add_library(ROOM::room ALIAS room)
        endif()
        if(TARGET room_utils AND NOT TARGET ROOM::room_utils)
            add_library(ROOM::room_utils ALIAS room_utils)
        endif()
    else()
        message(WARNING "EMStudio: ROOM subdirectory configured but target 'room' missing")
    endif()
else()
    message(FATAL_ERROR
        "EMStudio requires ROOM (EmModel Create / .emmodel.room).\n"
        "  Checkout https://github.com/IHP-GmbH/Room and configure with:\n"
        "    -DEMSTUDIO_ROOM_SOURCE_DIR=/path/to/Room\n"
        "  Or place a Room (or legacy CommonDB) checkout next to EMStudio:\n"
        "    ../Room  or  %USERPROFILE%/Documents/Room")
endif()
