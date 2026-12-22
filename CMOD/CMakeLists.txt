cmake_minimum_required(VERSION 3.25)

project(CMOD)
message(STATUS "== CMOD ==")

find_package(SndFile REQUIRED)

file(GLOB_RECURSE CMOD_SRC
    "${PROJECT_SOURCE_DIR}/src/*.cpp"
    "${PROJECT_SOURCE_DIR}/src/*.h"
)

list(REMOVE_ITEM CMOD_SRC
    "${PROJECT_SOURCE_DIR}/src/ModifierUsage.cpp"
    "${PROJECT_SOURCE_DIR}/src/ModifierUsage.hpp"
)

add_library(ModifierUsage STATIC
    src/ModifierUsage.cpp
    src/ModifierUsage.hpp
)
add_library(DISSCO::ModifierUsage ALIAS ModifierUsage)

target_include_directories(ModifierUsage PUBLIC
    "${PROJECT_SOURCE_DIR}/src"
)
target_compile_features(ModifierUsage PUBLIC cxx_std_20)

# The list of score marks, shared with LASSIE so both use the same names.
add_library(NotationMarks INTERFACE)
add_library(DISSCO::NotationMarks ALIAS NotationMarks)
target_include_directories(NotationMarks INTERFACE
    "${PROJECT_SOURCE_DIR}/src"
)
target_compile_features(NotationMarks INTERFACE cxx_std_20)

if(BUILD_TESTING)
    # Checks the modifier usage rules Bottom uses for every sound. Written by
    # Diyun (DiyunZ); restored after the code moved into CMOD. -- Tony Chai, 2026
    add_executable(ModifierUsageTests
        tests/ModifierUsageTests.cpp
    )
    target_link_libraries(ModifierUsageTests PRIVATE ModifierUsage)
    target_compile_features(ModifierUsageTests PRIVATE cxx_std_20)

    add_test(NAME CMOD.ModifierUsageTests COMMAND ModifierUsageTests)

    # Runs the real cmod program on the tutorial example projects and checks
    # the sound and particel it produces. -- Tony Chai, 2026
    add_executable(CmodExampleProjectsTests
        tests/CmodExampleProjectsTests.cpp
    )
    target_link_libraries(CmodExampleProjectsTests PRIVATE ${SNDFILE_LIBRARY})
    target_include_directories(CmodExampleProjectsTests PRIVATE ${SNDFILE_INCLUDE_DIR})
    target_compile_features(CmodExampleProjectsTests PRIVATE cxx_std_20)
    add_dependencies(CmodExampleProjectsTests CMOD)
    add_test(NAME CMOD.ExampleProjectsCompose
        COMMAND CmodExampleProjectsTests
            $<TARGET_FILE:CMOD>
            "${CMAKE_SOURCE_DIR}/Documents/examples/tutorial_sound"
    )
    # Each time limit is for that one test alone (not the whole run). This one
    # composes each project three times and takes 2-10 s; 60 s leaves room for
    # slow machines while a stuck run fails in a minute instead of five.
    # -- Tony Chai, 2026
    set_tests_properties(CMOD.ExampleProjectsCompose PROPERTIES TIMEOUT 60)

    # Renders an example project several ways that must not change the music
    # (4 render threads, DISSCO_PROFILE, GPU versus CPU in CUDA builds) and
    # checks each sound file is byte-identical to a 1-thread render.
    add_executable(CmodRenderParityTests
        tests/CmodRenderParityTests.cpp
    )
    target_link_libraries(CmodRenderParityTests PRIVATE ${SNDFILE_LIBRARY})
    target_include_directories(CmodRenderParityTests PRIVATE ${SNDFILE_INCLUDE_DIR})
    target_compile_features(CmodRenderParityTests PRIVATE cxx_std_20)
    add_dependencies(CmodRenderParityTests CMOD)
    add_test(NAME CMOD.RenderParity
        COMMAND CmodRenderParityTests
            $<TARGET_FILE:CMOD>
            "${CMAKE_SOURCE_DIR}/Documents/examples/tutorial_sound/tutorial_sound.dissco"
    )
    # Four renders of a 30 s piece (seven with a GPU); a few seconds each.
    set_tests_properties(CMOD.RenderParity PROPERTIES TIMEOUT 300)

    # Checks the functions composers type into LASSIE fields (RandomInt,
    # Select, Stochos, ...). CMOD is only built as a program, so this
    # compiles CMOD's sources (minus its main()) into the test. -- Tony Chai, 2026
    set(CMOD_TESTABLE_SRC ${CMOD_SRC})
    list(REMOVE_ITEM CMOD_TESTABLE_SRC "${PROJECT_SOURCE_DIR}/src/Main.cpp")
    add_executable(CmodFunctionTests
        tests/CmodFunctionTests.cpp
        ${CMOD_TESTABLE_SRC}
    )
    target_link_libraries(CmodFunctionTests PRIVATE
        ${SNDFILE_LIBRARY} PUGIXML MUPARSER LASS DISSCO::ModifierUsage)
    target_compile_features(CmodFunctionTests PRIVATE cxx_std_20)
    add_test(NAME CMOD.Functions COMMAND CmodFunctionTests)

    # Checks the functions that read from the event being built
    # (CURRENT_CHILD_NUM, GetPattern, ...) by running the real cmod program
    # on small generated projects and reading its particel. -- Tony Chai, 2026
    add_executable(CmodEventFunctionsTests
        tests/CmodEventFunctionsTests.cpp
    )
    target_link_libraries(CmodEventFunctionsTests PRIVATE DISSCO::NotationMarks)
    target_compile_features(CmodEventFunctionsTests PRIVATE cxx_std_20)
    add_dependencies(CmodEventFunctionsTests CMOD)
    add_test(NAME CMOD.EventFunctions
        COMMAND CmodEventFunctionsTests $<TARGET_FILE:CMOD>
    )
    # Under 1 s; 60 s is still plenty. -- Tony Chai, 2026
    set_tests_properties(CMOD.EventFunctions PROPERTIES TIMEOUT 60)

    # Checks what Bottom modifiers (RING_MOD, ...) do to the sound, by running
    # the real cmod program on small generated projects and measuring the
    # frequencies in the sound file it writes. -- Tony Chai, 2026
    add_executable(CmodModifierTests
        tests/CmodModifierTests.cpp
    )
    target_link_libraries(CmodModifierTests PRIVATE ${SNDFILE_LIBRARY})
    target_include_directories(CmodModifierTests PRIVATE ${SNDFILE_INCLUDE_DIR})
    target_compile_features(CmodModifierTests PRIVATE cxx_std_20)
    add_dependencies(CmodModifierTests CMOD)
    add_test(NAME CMOD.Modifiers
        COMMAND CmodModifierTests $<TARGET_FILE:CMOD>
    )
    # A few seconds; 60 s is still plenty. -- Tony Chai, 2026
    set_tests_properties(CMOD.Modifiers PROPERTIES TIMEOUT 60)

    # Checks where Stereo, Multi-Pan and Polar place sounds and partials, and
    # what the reverbs do to them, by running the real cmod
    # program and measuring every channel it writes. -- Tony Chai, 2026
    add_executable(CmodSpaceTests
        tests/CmodSpaceTests.cpp
    )
    target_link_libraries(CmodSpaceTests PRIVATE ${SNDFILE_LIBRARY})
    target_include_directories(CmodSpaceTests PRIVATE ${SNDFILE_INCLUDE_DIR})
    target_compile_features(CmodSpaceTests PRIVATE cxx_std_20)
    add_dependencies(CmodSpaceTests CMOD)
    add_test(NAME CMOD.Space
        COMMAND CmodSpaceTests $<TARGET_FILE:CMOD>
    )
    # A few seconds; 60 s is still plenty. -- Tony Chai, 2026
    set_tests_properties(CMOD.Space PROPERTIES TIMEOUT 60)

    # Checks where Discrete events place their children: sieves, layers,
    # Weights, envelopes and retries, read from the real cmod program's report.
    # -- Tony Chai, 2026
    add_executable(CmodDiscreteTests
        tests/CmodDiscreteTests.cpp
    )
    target_compile_features(CmodDiscreteTests PRIVATE cxx_std_20)
    add_dependencies(CmodDiscreteTests CMOD)
    add_test(NAME CMOD.Discrete
        COMMAND CmodDiscreteTests $<TARGET_FILE:CMOD>
    )
    # A few seconds; 60 s is still plenty. -- Tony Chai, 2026
    set_tests_properties(CMOD.Discrete PROPERTIES TIMEOUT 60)

    # Composes a 400-sound piece four times and checks the Seed decides the
    # piece. A few seconds in Release; 180 s leaves room for Debug
    # builds on CI. -- Tony Chai, 2026
    add_executable(CmodSeedTests
        tests/CmodSeedTests.cpp
    )
    target_compile_features(CmodSeedTests PRIVATE cxx_std_20)
    add_dependencies(CmodSeedTests CMOD)
    add_test(NAME CMOD.Seed
        COMMAND CmodSeedTests $<TARGET_FILE:CMOD>
    )
    set_tests_properties(CMOD.Seed PROPERTIES TIMEOUT 180)

    # Tag every test registered in this folder (including future ones) with
    # the "CMOD" label, so CI can run and report each part of DISSCO as its
    # own step (ctest -L '^CMOD$'). -- Tony Chai, 2026
    get_property(_cmod_tests DIRECTORY PROPERTY TESTS)
    set_tests_properties(${_cmod_tests} PROPERTIES LABELS CMOD)

    # On Linux, fill new memory with 0x55 instead of whatever was there, so
    # that using a value that was never set fails in every run rather than
    # once in a while. Other systems ignore this setting.
    set_tests_properties(${_cmod_tests} PROPERTIES ENVIRONMENT
        "GLIBC_TUNABLES=glibc.malloc.perturb=170:glibc.malloc.tcache_count=0")
endif()

add_executable(CMOD ${CMOD_SRC})
set(CMOD_EXECUTABLE_BASENAME "cmod")
set_target_properties(CMOD PROPERTIES
    OUTPUT_NAME "${CMOD_EXECUTABLE_BASENAME}"
)
# Bug fix: on Windows, project paths with letters outside the system code
# page reached cmod as "?". The manifest makes Windows give cmod UTF-8 paths;
# CMake merges it into cmod.exe's own manifest. -- Tony Chai, 2026
if(MSVC)
    target_sources(CMOD PRIVATE cmod.manifest)
endif()
# CMOD is consumed by LASSIE as a standalone subprocess (QProcess::start),
# not linked into it. No ENABLE_EXPORTS / WINDOWS_EXPORT_ALL_SYMBOLS is
# needed — and adding them just to "make the link work" backfires on
# Windows, where it requires an import library that no consumer actually uses.

### libsndfile must be linked in just the same way as it is in LASS ###
target_link_libraries(CMOD PUBLIC ${SNDFILE_LIBRARY})
target_link_libraries(CMOD PUBLIC PUGIXML)
# add_subdirectory(${CMAKE_SOURCE_DIR}/external-libs/muParser)
target_link_libraries(CMOD PUBLIC MUPARSER)
target_link_libraries(CMOD PUBLIC LASS)
target_link_libraries(CMOD PUBLIC DISSCO::ModifierUsage)
message(STATUS "libsndfile, pugixml, muParser, and LASS includes linked with target!")

# heavy libraries that won't change much from compile to compile in this project
target_precompile_headers(CMOD PRIVATE
    <pugixml.hpp>
    <sndfile.h>
    <vector>
    <string>
    <map>
    <memory>
    <iostream>
    <fstream>
    <sstream>
)

### _external_ library checkers for informative errors ###
if(NOT SNDFILE_FOUND)
    message(SEND_ERROR "Couldn't find libsndfile, won't go well; check BUILDING docs")
else()
    message(STATUS "Found libsndfile install!")
endif()

# set "default" location of the CMOD binary (directory) for use in LASSIE
if(NOT CMOD_BINARY)
    set(CMOD_BINARY
        "${CMAKE_CURRENT_BINARY_DIR}/${CMOD_EXECUTABLE_BASENAME}"
        PARENT_SCOPE
    )
    message(STATUS "CMOD_BINARY set")
endif()
message(STATUS "CMOD_BINARY set to ${CMOD_BINARY}")

include(GNUInstallDirs)
if(APPLE)
    install(TARGETS CMOD
        RUNTIME DESTINATION lassie.app/Contents/MacOS
        COMPONENT Runtime
    )
else()
    install(TARGETS CMOD
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT Runtime
    )
endif()

# Ship libsndfile's runtime DLL alongside the executables on Windows when
# FindSndFile resolved to the FetchContent prebuilt (vcpkg / brew / apt
# installs put it in a system-discoverable place and don't need this).
# windeployqt only knows about Qt DLLs, so this is on us.
if(WIN32 AND SNDFILE_DLL)
    install(FILES "${SNDFILE_DLL}"
        DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT Runtime
    )
endif()

message(STATUS "DONE!")
