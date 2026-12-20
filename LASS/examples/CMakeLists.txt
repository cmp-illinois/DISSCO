# The LASS sample programs, built when BUILD_LASS_EXAMPLES is ON (the
# option used to do nothing). Each file becomes its own program, named after
# the file with a "lass-" prefix (sample0.cpp -> lass-sample0), linked to LASS.
# -- Tony Chai, 2026
file(GLOB LASS_EXAMPLE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cxx)

foreach(source ${LASS_EXAMPLE_SOURCES})
    get_filename_component(name ${source} NAME_WE)
    add_executable(lass-${name} ${source})
    target_link_libraries(lass-${name} PRIVATE LASS)
    target_compile_features(lass-${name} PRIVATE cxx_std_20)
endforeach()

# One ctest per example (LASS.Example.<name>, label LASS): the program runs in
# its own folder under the build folder, must end with exit code 0 and must
# write its output files (RunExample.cmake checks each one by name). Only
# registered when BUILD_LASS_EXAMPLES is ON, so CI does not run them.
# -- Tony Chai, 2026
if(BUILD_TESTING)
    set(LASS_EXAMPLE_RUN_DIR ${CMAKE_CURRENT_BINARY_DIR}/run)
    set(LASS_EXAMPLE_INPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/inputs)

    # What each example writes; examples not listed here write <name>.au.
    set(LASS_EXAMPLE_OUTPUTS_complex complex-200l.au)
    set(LASS_EXAMPLE_OUTPUTS_sampleclipping1
        sampleclipping1-NONE.au sampleclipping1-CLIP.au sampleclipping1-SCALE.au
        sampleclipping1-CHANNEL_SCALE.au sampleclipping1-ANTICLIP.au
        sampleclipping1-CHANNEL_ANTICLIP.au)
    set(LASS_EXAMPLE_OUTPUTS_samplelib1 library1)
    set(LASS_EXAMPLE_OUTPUTS_samplelib3 "")   # only prints the library
    set(LASS_EXAMPLE_OUTPUTS_samplemultiply samplemult.au)
    set(LASS_EXAMPLE_OUTPUTS_samplemultiply2 samplemult.au)
    set(LASS_EXAMPLE_OUTPUTS_test test.au)
    set(LASS_EXAMPLE_OUTPUTS_whitenoise whitenoise.au whitenoise-orig.au)
    foreach(multipan samplemultipan1 samplemultipan2)
        set(LASS_EXAMPLE_OUTPUTS_${multipan} ${multipan}.au)
        foreach(channel RANGE 7)
            list(APPEND LASS_EXAMPLE_OUTPUTS_${multipan} ${multipan}_chan${channel}.au)
        endforeach()
    endforeach()

    # Inputs for the examples that read something.
    # sampleFreqEnv asks which method to use: f (FREQUENCY).
    file(WRITE ${LASS_EXAMPLE_INPUT_DIR}/sampleFreqEnv.txt "f\n")
    # test asks for one sound (440 Hz, 2 partials at 1 and 0.5, deviation 0.1,
    # loudness 200, 1 second), no changes, then writes test.au.
    file(WRITE ${LASS_EXAMPLE_INPUT_DIR}/test.txt
         "1\n440\n2\n1\n0.5\n0.1\n200\n1\n0\n2\ntest.au\n")
    # samplemultiply2 multiplies envelopes 27 and 34 of an envelope library
    # "testlib" that is not in the repository; this one has 35 simple
    # rise-and-fall envelopes, just enough for the program to run.
    set(testlib "35\n\n")
    foreach(index RANGE 1 35)
        string(APPEND testlib "Envelope ${index}\n3\n"
               "0 0 LINEAR FLEXIBLE 0.5\n0.5 1 LINEAR FLEXIBLE 0.5\n1 0\n")
    endforeach()
    file(WRITE ${LASS_EXAMPLE_INPUT_DIR}/samplemultiply2/testlib "${testlib}")
    set(LASS_EXAMPLE_COPY_samplemultiply2 ${LASS_EXAMPLE_INPUT_DIR}/samplemultiply2/testlib)
    # samplelib3 and samplelib4 read the library samplelib1 writes.
    set(LASS_EXAMPLE_COPY_samplelib3 ${LASS_EXAMPLE_RUN_DIR}/samplelib1/library1)
    set(LASS_EXAMPLE_COPY_samplelib4 ${LASS_EXAMPLE_RUN_DIR}/samplelib1/library1)

    foreach(source ${LASS_EXAMPLE_SOURCES})
        get_filename_component(name ${source} NAME_WE)
        set(workdir ${LASS_EXAMPLE_RUN_DIR}/${name})
        file(MAKE_DIRECTORY ${workdir})

        if(DEFINED LASS_EXAMPLE_OUTPUTS_${name})
            set(outputs "${LASS_EXAMPLE_OUTPUTS_${name}}")
        else()
            set(outputs ${name}.au)
        endif()
        set(input "")
        if(EXISTS ${LASS_EXAMPLE_INPUT_DIR}/${name}.txt)
            set(input ${LASS_EXAMPLE_INPUT_DIR}/${name}.txt)
        endif()
        # A ; inside one -D argument would split it, so the lists use |.
        string(REPLACE ";" "|" outputs "${outputs}")
        string(REPLACE ";" "|" copies "${LASS_EXAMPLE_COPY_${name}}")

        add_test(NAME LASS.Example.${name}
                 COMMAND ${CMAKE_COMMAND}
                         -DPROGRAM=$<TARGET_FILE:lass-${name}>
                         -DNAME=${name}
                         -DWORKDIR=${workdir}
                         -DOUTPUTS=${outputs}
                         -DINPUT=${input}
                         -DCOPY_FILES=${copies}
                         -P ${CMAKE_CURRENT_SOURCE_DIR}/RunExample.cmake
                 WORKING_DIRECTORY ${workdir})
        set_tests_properties(LASS.Example.${name} PROPERTIES LABELS LASS TIMEOUT 120)
    endforeach()

    # samplelib1 writes the library that samplelib3 and samplelib4 read.
    set_tests_properties(LASS.Example.samplelib1 PROPERTIES
                         FIXTURES_SETUP LassExampleLibrary1)
    set_tests_properties(LASS.Example.samplelib3 LASS.Example.samplelib4 PROPERTIES
                         FIXTURES_REQUIRED LassExampleLibrary1)
endif()
