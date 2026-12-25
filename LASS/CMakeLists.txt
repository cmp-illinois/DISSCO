cmake_minimum_required(VERSION 3.25)

project(LASS)
message(STATUS "== LASS ==")

if(PROJECT_IS_TOP_LEVEL AND BUILD_TESTING)
    enable_testing()
endif()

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

# CUDA is optional at build time and selected again at render time. Builds on
# machines without nvcc retain the existing CPU filter path.
option(LASS_ENABLE_CUDA "Build the optional CUDA filters" ON)
if(LASS_ENABLE_CUDA)
    include(CheckLanguage)
    check_language(CUDA)
    if(CMAKE_CUDA_COMPILER)
        enable_language(CUDA)
        find_package(CUDAToolkit QUIET)
    endif()
endif()

### in the future, we may fork LASS and let it be shared if we find a viable LASS install
add_library(LASS STATIC ${LASS_SRC})

set(LASS_CUDA_ENABLED OFF)
if(LASS_ENABLE_CUDA AND CMAKE_CUDA_COMPILER AND CUDAToolkit_FOUND)
    set(LASS_CUDA_ENABLED ON)
    target_sources(LASS PRIVATE
        CUDA/CudaRuntime.cu
        CUDA/Biquad/BiquadCuda.cu
        CUDA/LPComb/LPCombCuda.cu)
    target_compile_definitions(LASS PRIVATE LASS_WITH_CUDA=1)
    target_link_libraries(LASS PUBLIC CUDA::cudart_static)
    set_target_properties(LASS PROPERTIES
        CUDA_STANDARD 17 CUDA_STANDARD_REQUIRED ON
        CUDA_RUNTIME_LIBRARY Static)
    message(STATUS "CUDA biquad filtering enabled (runtime GPU detection)")
    message(STATUS "CUDA low-pass comb filtering enabled (runtime GPU detection)")

    if(BUILD_TESTING)
        add_executable(lass-cuda-biquad-test CUDA/Biquad/BiquadCudaTest.cpp)
        target_link_libraries(lass-cuda-biquad-test PRIVATE LASS)
        add_test(NAME lass-cuda-biquad COMMAND lass-cuda-biquad-test)
        set_tests_properties(lass-cuda-biquad PROPERTIES SKIP_RETURN_CODE 77)

        add_executable(lass-cuda-lpcomb-test CUDA/LPComb/LPCombCudaTest.cpp)
        target_link_libraries(lass-cuda-lpcomb-test PRIVATE LASS)
        target_compile_definitions(lass-cuda-lpcomb-test PRIVATE LASS_TEST_LPCOMB_WITH_CUDA=1)
        add_test(NAME lass-cuda-lpcomb COMMAND lass-cuda-lpcomb-test)
        set_tests_properties(lass-cuda-lpcomb PROPERTIES SKIP_RETURN_CODE 77)
    endif()
elseif(LASS_ENABLE_CUDA)
    message(STATUS "CUDA compiler or toolkit unavailable; using CPU filters")
endif()

if(BUILD_TESTING)
    add_executable(lass-biquad-benchmark CUDA/Biquad/BiquadBenchmark.cpp)
    target_link_libraries(lass-biquad-benchmark PRIVATE LASS)
    add_executable(lass-lpcomb-benchmark CUDA/LPComb/LPCombBenchmark.cpp)
    target_link_libraries(lass-lpcomb-benchmark PRIVATE LASS)
    if(LASS_CUDA_ENABLED)
        target_compile_definitions(lass-biquad-benchmark PRIVATE LASS_BENCH_WITH_CUDA=1)
        target_compile_definitions(lass-lpcomb-benchmark PRIVATE LASS_BENCH_WITH_CUDA=1)
    else()
        add_executable(lass-lpcomb-cpu-test CUDA/LPComb/LPCombCudaTest.cpp)
        target_link_libraries(lass-lpcomb-cpu-test PRIVATE LASS)
        add_test(NAME lass-lpcomb-cpu COMMAND lass-lpcomb-cpu-test)
    endif()
endif()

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

### _external_ library checker for informative errors ###
if(NOT SNDFILE_FOUND)
    message(SEND_ERROR "Couldn't find libsndfile, won't go well; check BUILDING docs")
else()
    message(STATUS "Found libsndfile install!")
endif()

message(STATUS "DONE!")
