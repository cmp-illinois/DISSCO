# Runs one LASS example program for its ctest (LASS.Example.<name>) and checks
# what it did. Called as:
#   cmake -DPROGRAM=... -DNAME=... -DWORKDIR=... -DOUTPUTS=a|b
#         [-DINPUT=file] [-DCOPY_FILES=x|y] -P RunExample.cmake
# WORKDIR is the example's own folder (the program runs there). Every check
# that fails is reported by name; all of them are made before the test fails.
# -- Tony Chai, 2026

# The lists come with | between items (a ; would split the -D argument).
string(REPLACE "|" ";" OUTPUTS "${OUTPUTS}")
string(REPLACE "|" ";" COPY_FILES "${COPY_FILES}")

# Files the program needs (an envelope library, ...) are copied in fresh, so
# a program that rewrites them cannot change the next run.
foreach(file IN LISTS COPY_FILES)
    if(NOT EXISTS "${file}")
        message(FATAL_ERROR "FAILED [${NAME}: input file] ${file} is missing "
                            "(the test that makes it must run first).")
    endif()
    file(COPY "${file}" DESTINATION "${WORKDIR}")
endforeach()

# Outputs from an earlier run are removed, so an old file cannot pass the check.
foreach(output IN LISTS OUTPUTS)
    file(REMOVE "${WORKDIR}/${output}")
endforeach()

if(INPUT)
    execute_process(COMMAND "${PROGRAM}" INPUT_FILE "${INPUT}"
                    WORKING_DIRECTORY "${WORKDIR}"
                    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log)
else()
    execute_process(COMMAND "${PROGRAM}" WORKING_DIRECTORY "${WORKDIR}"
                    RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE log)
endif()
file(WRITE "${WORKDIR}/${NAME}.log" "${log}")

set(failures 0)
if(NOT result STREQUAL "0")
    message("FAILED [${NAME}: exit code] the program ended with '${result}' "
            "instead of 0 (its output is in ${NAME}.log).")
    math(EXPR failures "${failures} + 1")
endif()
foreach(output IN LISTS OUTPUTS)
    if(NOT EXISTS "${WORKDIR}/${output}")
        message("FAILED [${NAME}: writes ${output}] the file was not written.")
        math(EXPR failures "${failures} + 1")
    else()
        file(SIZE "${WORKDIR}/${output}" size)
        if(size EQUAL 0)
            message("FAILED [${NAME}: writes ${output}] the file is empty.")
            math(EXPR failures "${failures} + 1")
        endif()
    endif()
endforeach()

if(failures GREATER 0)
    message(FATAL_ERROR "${NAME}: ${failures} check(s) failed.")
endif()
list(LENGTH OUTPUTS count)
message("${NAME}: exit code 0, ${count} output file(s) written.")
