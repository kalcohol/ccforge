# The runner supplies QEMU and a target sysroot. Pass a CPU per test instead
# of registering the executable with CMake's default emulator arguments.
list(GET CMAKE_CROSSCOMPILING_EMULATOR 0 qemu)
foreach(target IN ITEMS vector_length vector_length_control)
    add_executable(${target} vector_length.cpp)
    target_link_libraries(${target} PRIVATE forge::std)
    target_compile_options(${target} PRIVATE -O3 -g0 -fno-fast-math -ffp-contract=off -save-temps=obj)
endforeach()
target_compile_options(vector_length_control PRIVATE -fno-vectorize -fno-slp-vectorize)

foreach(bits IN ITEMS 128 256 512 1024)
    if(CMAKE_SYSTEM_PROCESSOR STREQUAL "aarch64")
        math(EXPR bytes "${bits} / 8")
        set(cpu "max,sve-default-vector-length=${bytes}")
    elseif(CMAKE_SYSTEM_PROCESSOR STREQUAL "riscv64")
        set(cpu "rv64,v=true,vlen=${bits},elen=64,vext_spec=v1.0")
    else()
        message(FATAL_ERROR "Vector length checks require an SVE or RVV target")
    endif()
    foreach(target IN ITEMS vector_length vector_length_control projected_covariance sliding_window)
        add_test(NAME ${target}_${bits}
            COMMAND "${qemu}" -cpu "${cpu}" -L "${CMAKE_SYSROOT}" "$<TARGET_FILE:${target}>" "${bits}")
    endforeach()
endforeach()
