cmake_minimum_required(VERSION 3.20)

# Reuse a single configure directory to exercise transitions in both directions.
function(check_config mode deployment expected)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -G "${CCFORGE_GENERATOR}"
            -S "${CMAKE_CURRENT_LIST_DIR}" -B "${CCFORGE_WORK}"
            "-DCMAKE_CXX_COMPILER=${CCFORGE_COMPILER}"
            "-DCMAKE_CXX_STANDARD=${CCFORGE_STANDARD}"
            "-DCMAKE_OSX_SYSROOT=${CCFORGE_SDK}"
            "-DFORGE_ENABLE_FORGE_IO=${mode}"
            "-DDEPLOYMENT=${deployment}" "-DEXPECT_ENABLED=${expected}"
            -DUNIVERSAL=OFF -DBAD_LINK=OFF ${ARGN}
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(expected STREQUAL "REJECT")
        if(NOT status EQUAL 0 AND error MATCHES "FORGE_ENABLE_FORGE_IO=ON requires")
            return()
        endif()
    elseif(status EQUAL 0)
        return()
    endif()
    message(FATAL_ERROR "Unexpected kqueue result for ${ARGV}\n${output}\n${error}")
endfunction()

check_config(AUTO 12.0 ON)
check_config(AUTO 11.0 OFF)
check_config(ON 11.0 REJECT)
check_config(AUTO 12.0 OFF -DUNIVERSAL=ON)
check_config(AUTO 12.0 OFF -DBAD_LINK=ON)
check_config(ON 12.0 ON)
check_config(OFF 12.0 OFF)
