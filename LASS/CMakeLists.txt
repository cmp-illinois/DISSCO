cmake_minimum_required(VERSION 3.25)

project(LASS)
message(STATUS "== LASS ==")

find_package(SndFile REQUIRED)

file(GLOB_RECURSE LASS_SRC
    "${PROJECT_SOURCE_DIR}/src/*.cpp"
    "${PROJECT_SOURCE_DIR}/src/*.h"
)

### not exactly sure how we want to deal with these, so disabled for now -Jacob ###
# file(GLOB_RECURSE EXAMPLES_SRC
#     "${EXAMPLES_DIR}/*.cpp"
#     "${EXAMPLES_DIR}/*.cxx"
# )

### in the future, we may fork LASS and let it be shared if we find a viable LASS install
add_library(LASS STATIC ${LASS_SRC})

### libsndfile must be linked in just the same way as it is in CMOD ###
target_link_libraries(LASS PUBLIC ${SNDFILE_LIBRARY})
message(STATUS "libsndfile linked with target!")

if(APPLE)
    target_link_libraries(LASS PUBLIC "-framework Accelerate")
    message(STATUS "Accelerate framework linked for vDSP reverb optimisation!")
endif()

target_include_directories(LASS PUBLIC
    "${PROJECT_SOURCE_DIR}/src"
    ${SNDFILE_INCLUDE_DIR}
)
message(STATUS "libsndfile included in target!")

### CUDA renderer for a sound's partials, used at run time when a working CUDA
### GPU is present (LASS_PIPELINE=cpu opts out). See gpu/GpuFastSound.h.
### DISSCO_ENABLE_CUDA: AUTO (default) builds it when CMake finds a CUDA
### compiler and otherwise builds without it; ON requires it; OFF skips it.
set(DISSCO_ENABLE_CUDA AUTO CACHE STRING "Build LASS's CUDA partial renderer: AUTO, ON or OFF")
set_property(CACHE DISSCO_ENABLE_CUDA PROPERTY STRINGS AUTO ON OFF)
set(LASS_BUILD_CUDA OFF)
if(DISSCO_ENABLE_CUDA STREQUAL "AUTO")
    include(CheckLanguage)
    check_language(CUDA)
    if(CMAKE_CUDA_COMPILER)
        set(LASS_BUILD_CUDA ON)
    else()
        message(STATUS "LASS CUDA renderer: no CUDA compiler found, building without it")
    endif()
elseif(DISSCO_ENABLE_CUDA)
    set(LASS_BUILD_CUDA ON)
endif()
if(LASS_BUILD_CUDA)
    # Without CMAKE_CUDA_ARCHITECTURES, CMake's default architecture is used
    # (its PTX also runs on newer GPUs); pass -DCMAKE_CUDA_ARCHITECTURES=native
    # to build for the GPU in this machine.
    enable_language(CUDA)
    if(NOT CMAKE_CUDA_ARCHITECTURES)
        if(CMAKE_CUDA_ARCHITECTURES_DEFAULT)
            set(CMAKE_CUDA_ARCHITECTURES ${CMAKE_CUDA_ARCHITECTURES_DEFAULT})
        else()
            set(CMAKE_CUDA_ARCHITECTURES all-major)
        endif()
    endif()
    find_package(CUDAToolkit REQUIRED)
    target_sources(LASS PRIVATE
        "${PROJECT_SOURCE_DIR}/gpu/GpuFastSound.cpp"
        "${PROJECT_SOURCE_DIR}/gpu/GpuSynth.cu"
    )
    target_include_directories(LASS PRIVATE "${PROJECT_SOURCE_DIR}/gpu")
    target_compile_definitions(LASS PUBLIC LASS_HAVE_CUDA)
    # Static runtime: the program still starts (and renders on the CPU) on
    # machines without CUDA; only the NVIDIA driver is needed to use a GPU.
    target_link_libraries(LASS PUBLIC CUDA::cudart_static)
    # The LASS target exists before CUDA is enabled, so set its architectures here.
    set_target_properties(LASS PROPERTIES
        CUDA_ARCHITECTURES "${CMAKE_CUDA_ARCHITECTURES}"
        CUDA_STANDARD 20 CUDA_STANDARD_REQUIRED ON)
    # The device code repeats the CPU's separately rounded float operations;
    # fused multiply-adds would round differently.
    target_compile_options(LASS PRIVATE $<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>)
    message(STATUS "LASS CUDA renderer enabled (architectures: ${CMAKE_CUDA_ARCHITECTURES})")
endif()

### _external_ library checker for informative errors ###
if(NOT SNDFILE_FOUND)
    message(SEND_ERROR "Couldn't find libsndfile, won't go well; check BUILDING docs")
else()
    message(STATUS "Found libsndfile install!")
endif()

if(BUILD_TESTING)
    add_executable(LASSTests
        tests/LASSTests.cpp
    )
    target_link_libraries(LASSTests PRIVATE LASS)
    target_compile_features(LASSTests PRIVATE cxx_std_20)

    add_test(NAME LASS.UnitTests COMMAND LASSTests)

    # Checks what envelopes produce: values over time, sample-by-sample
    # playback, copies, and saving/loading the envelope library. -- Tony Chai, 2026
    add_executable(LassEnvelopeTests
        tests/LassEnvelopeTests.cpp
    )
    target_link_libraries(LassEnvelopeTests PRIVATE LASS)
    # The CUDA renderer's formulas are checked on machines without CUDA too.
    target_include_directories(LassEnvelopeTests PRIVATE gpu)
    target_compile_features(LassEnvelopeTests PRIVATE cxx_std_20)
    add_test(NAME LASS.Envelopes COMMAND LassEnvelopeTests)

    # Plays sine waves through each filter type (MakeFilter in LASSIE) and
    # compares their loudness with the published design. -- Tony Chai, 2026
    add_executable(LassFilterTests
        tests/LassFilterTests.cpp
    )
    target_link_libraries(LassFilterTests PRIVATE LASS)
    target_compile_features(LassFilterTests PRIVATE cxx_std_20)
    add_test(NAME LASS.Filters COMMAND LassFilterTests)

    # Tag every test registered in this folder (including future ones) with
    # the "LASS" label, so CI can run and report each part of DISSCO as its
    # own step (ctest -L '^LASS$'). -- Tony Chai, 2026
    get_property(_lass_tests DIRECTORY PROPERTY TESTS)
    set_tests_properties(${_lass_tests} PROPERTIES LABELS LASS)
endif()

# Bug fix: BUILD_LASS_EXAMPLES (declared in the root CMakeLists.txt) was
# never read, so turning it on built nothing. It now builds the sample
# programs in examples/. -- Tony Chai, 2026
if(BUILD_LASS_EXAMPLES)
    add_subdirectory(examples)
endif()

message(STATUS "DONE!")