# Track the compiler's actual header selection, including implicit headers
# and the *absence* of a file. A fresh dependency pass runs on every configure.
# Distinguish a configuration without a scanner from a failed dependency pass.
function(_forge_probe_dependencies output source result)
    set(${output} "" PARENT_SCOPE)
    set(${output}_missing FALSE PARENT_SCOPE)
    set(${output}_outer_only FALSE PARENT_SCOPE)
    # Directory properties from a toolchain file can hide even direct headers.
    if(CMAKE_TOOLCHAIN_FILE)
        return()
    endif()
    set(${output}_outer_only TRUE PARENT_SCOPE)
    if(NOT CMAKE_GENERATOR MATCHES "^(Ninja|Unix Makefiles|NMake Makefiles)$"
            OR NOT CMAKE_CXX_COMPILE_OBJECT MATCHES "<DEFINES> +<INCLUDES> +<FLAGS>"
            OR CMAKE_CXX_COMPILER_LAUNCHER OR CMAKE_CXX_COMPILER_ARG1 OR CMAKE_CROSSCOMPILING
            OR CMAKE_CXX_COMPILER_TARGET OR CMAKE_CXX_COMPILER_EXTERNAL_TOOLCHAIN
            OR CMAKE_SYSROOT OR CMAKE_SYSROOT_COMPILE OR CMAKE_OSX_ARCHITECTURES
            OR CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_MSVC_RUNTIME_LIBRARY
            OR CMAKE_POSITION_INDEPENDENT_CODE
            OR NOT "$ENV{CL}$ENV{_CL_}" STREQUAL ""
            OR NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang|MSVC)$")
        return()
    endif()
    foreach(_library IN LISTS CMAKE_REQUIRED_LIBRARIES)
        if(TARGET "${_library}")
            if(NOT _library STREQUAL "Threads::Threads")
                return()
            endif()
            foreach(_property INTERFACE_COMPILE_OPTIONS INTERFACE_COMPILE_DEFINITIONS
                    INTERFACE_INCLUDE_DIRECTORIES INTERFACE_LINK_LIBRARIES)
                get_target_property(_usage "${_library}" ${_property})
                if(_usage)
                    return()
                endif()
            endforeach()
        endif()
    endforeach()

    # A try_compile scratch directory and our scan directory differ.
    # Accept only absolute search roots and known non-path options. Avoid
    # response files, forced includes, compiler wrappers and custom rules.
    foreach(_env IN ITEMS CPATH CPLUS_INCLUDE_PATH CXX_INCLUDE_PATH INCLUDE)
        if(NOT "$ENV{${_env}}" STREQUAL "")
            file(TO_CMAKE_PATH "$ENV{${_env}}" _paths)
            if(_paths MATCHES "(^|;)(;|$)")
                return()
            endif()
            foreach(_path IN LISTS _paths)
                if(NOT IS_ABSOLUTE "${_path}")
                    return()
                endif()
            endforeach()
        endif()
    endforeach()
    string(TOUPPER "${CMAKE_TRY_COMPILE_CONFIGURATION}" _config)
    separate_arguments(_flags NATIVE_COMMAND
        "${CMAKE_CXX_FLAGS} ${CMAKE_REQUIRED_FLAGS} ${CMAKE_CXX_FLAGS_${_config}}")
    set(_next_path FALSE)
    foreach(_flag IN LISTS _flags)
        if(_next_path)
            set(_path "${_flag}")
            set(_next_path FALSE)
        elseif(_flag MATCHES "^(-I|-isystem|-iquote|-idirafter|-imsvc|/[Ii]|/external:[Ii])(.*)$")
            set(_path "${CMAKE_MATCH_2}")
            if(_path STREQUAL "")
                set(_next_path TRUE)
                continue()
            endif()
        elseif(_flag MATCHES "^[-/][DU][A-Za-z_][A-Za-z_0-9]*(=.*)?$"
                OR _flag MATCHES "^-(std=|stdlib=|O|g|W|fsanitize=|fno-omit-frame-pointer|pthread)[a-zA-Z0-9_=+.,-]*$"
                OR _flag MATCHES "^[-/](std:c[+][+]|W|EH|GR|O|Z|M|permissive)[A-Za-z0-9_:+-]*$")
            continue()
        else()
            return()
        endif()
        if(NOT IS_ABSOLUTE "${_path}")
            return()
        endif()
    endforeach()
    if(_next_path)
        return()
    endif()

    # Mirror <DEFINES> <INCLUDES> <FLAGS>. In particular an -I inside
    # CMAKE_REQUIRED_FLAGS comes *after* CMAKE_REQUIRED_INCLUDES.
    set(_options "-D${result}" ${CMAKE_REQUIRED_DEFINITIONS})
    foreach(_definition IN LISTS _options)
        if(NOT _definition MATCHES "^[-/]D[A-Za-z_][A-Za-z_0-9]*(=.*)?$")
            return()
        endif()
    endforeach()
    foreach(_path IN LISTS CMAKE_CXX_STANDARD_INCLUDE_DIRECTORIES)
        if(NOT _path IN_LIST CMAKE_REQUIRED_INCLUDES)
            return()
        endif()
    endforeach()
    foreach(_path IN LISTS CMAKE_REQUIRED_INCLUDES)
        if(NOT IS_ABSOLUTE "${_path}" OR _path MATCHES "\\$<")
            return()
        endif()
        list(APPEND _options "-I${_path}")
    endforeach()
    _forge_select_cxx_standard_compile_option(_std "${CMAKE_CXX_STANDARD}")
    list(APPEND _options ${_flags} ${_std})
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND POLICY CMP0091)
        cmake_policy(GET CMP0091 _runtime_policy)
        if(_runtime_policy STREQUAL "NEW")
            if(_config STREQUAL "DEBUG")
                list(APPEND _options /MDd)
            else()
                list(APPEND _options /MD)
            endif()
        endif()
    endif()
    if(APPLE)
        # CMake can select an SDK for the compiler without filling the
        # user-facing CMAKE_OSX_SYSROOT cache entry. Use that same SDK or
        # defer to try_compile if the selection cannot be reproduced.
        if(IS_DIRECTORY "${CMAKE_OSX_SYSROOT}")
            set(_sdk "${CMAKE_OSX_SYSROOT}")
        elseif(CMAKE_CXX_COMPILER_APPLE_SYSROOT_REQUIRED
                AND IS_DIRECTORY "${_CMAKE_OSX_SYSROOT_PATH}")
            set(_sdk "${_CMAKE_OSX_SYSROOT_PATH}")
        else()
            return()
        endif()
        list(APPEND _options -isysroot "${_sdk}")
    endif()

    # This copy is for dependency discovery only. Leave the tested source
    # untouched. Keep scanning past deliberate #errors and missing headers,
    # recording whether a guarded include actually resolved on this pass.
    string(REGEX REPLACE "#[ \t]*error[^\n]*" "forge_probe_error" _input "${source}")
    string(REGEX REPLACE "#[ \t]*include[ \t]*(<[A-Za-z0-9_./+-]+>)"
        "#if __has_include(\\1)\n#include \\1\n#else\n__ccforge_probe_header_absent_${result}\n#endif" _input "${_input}")
    set(_dir "${CMAKE_CURRENT_BINARY_DIR}${CMAKE_FILES_DIRECTORY}/ForgeProbe")
    file(MAKE_DIRECTORY "${_dir}")
    set(_file "${_dir}/inputs.cpp")
    set(_deps "${_dir}/inputs.d")
    set(_text "${_dir}/inputs.i")
    file(WRITE "${_file}" "${_input}\n")
    file(REMOVE "${_deps}" "${_text}")
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        set(_scan /nologo /P "/Fi${_text}" /sourceDependencies "${_deps}")
    elseif(MSVC)
        return()
    else()
        set(_scan -E -MD -MF "${_deps}" -MT forge -o "${_text}")
    endif()
    # A failed or incomplete scan must not downgrade to a weaker cache key.
    set(${output}_outer_only FALSE PARENT_SCOPE)
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" ${_options} ${_scan} "${_file}"
        RESULT_VARIABLE _rc OUTPUT_QUIET ERROR_QUIET)
    if(NOT _rc STREQUAL "0" OR NOT EXISTS "${_deps}" OR NOT EXISTS "${_text}")
        return()
    endif()
    # The expansion catches __has_include branches which never include the
    # optional header. The dependency digests also cover inactive text.
    file(SHA256 "${_text}" _expanded)
    # Only an active, required include can emit this sentinel. In particular
    # an optional header guarded by the original probe cannot short-circuit
    # its independent feature-test macro check.
    if(source MATCHES "#[ \t]*include[ \t]*<(hive|mdspan|simd|linalg|inplace_vector)>")
        file(READ "${_text}" _body)
        string(FIND "${_body}" "__ccforge_probe_header_absent_${result}" _absent)
        if(NOT _absent EQUAL -1)
            set(${output}_missing TRUE PARENT_SCOPE)
        endif()
    endif()
    file(READ "${_deps}" _data)
    # Many checks resolve exactly the same dependency list. Read each
    # content set once per configure, even when the expansions differ.
    string(SHA256 _set "${_data}")
    get_property(_digest GLOBAL PROPERTY "_forge_dependencies_${_set}")
    if(_digest)
        set(${output} "${_expanded}${_digest}" PARENT_SCOPE)
        return()
    endif()
    set(_files "")
    if(MSVC)
        string(JSON _n ERROR_VARIABLE _error LENGTH "${_data}" Data Includes)
        if(_error)
            return()
        endif()
        while(_n GREATER 0)
            math(EXPR _n "${_n} - 1")
            string(JSON _path GET "${_data}" Data Includes ${_n})
            file(TO_CMAKE_PATH "${_path}" _path)
            list(APPEND _files "${_path}")
        endwhile()
    else()
        if(NOT _data MATCHES "^forge:" OR _data MATCHES "[;#$]")
            return()
        endif()
        string(REPLACE "\\\n" " " _data "${_data}")
        string(SUBSTRING "${_data}" 6 -1 _data)
        separate_arguments(_files UNIX_COMMAND "${_data}")
        if(NOT "${_file}" IN_LIST _files)
            return()
        endif()
        list(REMOVE_ITEM _files "${_file}")
    endif()
    set(_key "")
    foreach(_file_path IN LISTS _files)
        if(NOT IS_ABSOLUTE "${_file_path}" OR NOT EXISTS "${_file_path}" OR IS_DIRECTORY "${_file_path}")
            return()
        endif()
        string(SHA256 _id "${_file_path}")
        get_property(_digest GLOBAL PROPERTY "_forge_header_${_id}")
        if(NOT _digest)
            file(SHA256 "${_file_path}" _digest)
            set_property(GLOBAL PROPERTY "_forge_header_${_id}" "${_digest}")
        endif()
        string(APPEND _key "${_id}${_digest}")
    endforeach()
    string(SHA256 _hash "${_key}")
    set_property(GLOBAL PROPERTY "_forge_dependencies_${_set}" "${_hash}")
    set(${output} "${_expanded}${_hash}" PARENT_SCOPE)
endfunction()

# A location alone does not distinguish a language error from a failed
# compiler, assembler or filesystem. Recognize a small set of diagnostics
# on the probe itself. Other formats (including translations) simply retry.
function(_forge_language_rejection output source log)
    set(${output} FALSE PARENT_SCOPE)
    if(log MATCHES "internal compiler error|fatal error|[Kk]illed|unable to execute command")
        return()
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        # Unknown name/member, no viable overload, failed static_assert.
        if(log MATCHES "src[.]cxx\\([0-9]+(,[0-9]+)?\\): error C(2039|2065|2653|2672|2338|3861):")
            set(${output} TRUE PARENT_SCOPE)
        endif()
        return()
    endif()
    if(NOT log MATCHES "src[.]cxx:[0-9]+(:[0-9]+)?: error: ([^\r\n]+)")
        return()
    endif()
    set(_reason "${CMAKE_MATCH_2}")
    if(_reason MATCHES "^(static assertion failed|no (matching function|match for call|viable overloaded|member named|type named|template named)|use of (undeclared identifier|deleted function)|unknown type name|invalid reference to)"
            OR _reason MATCHES "^['‘][^'’]+['’] (is not a member of|was not declared|has not been declared|in namespace .* does not name)")
        set(${output} TRUE PARENT_SCOPE)
        return()
    endif()
    # GCC retains '#error' in the diagnostic, Clang prints the payload.
    string(REGEX REPLACE "^#error +" "" _message "${_reason}")
    string(FIND "${source}\n" "#error ${_message}\n" _directive)
    if(NOT _directive EQUAL -1)
        set(${output} TRUE PARENT_SCOPE)
    endif()
endfunction()

# Use the documented source-file signature shared by CMake 3.20 and newer.
# Preserve the inputs and cache convention of CheckCXXSourceCompiles.
function(_forge_try_probe source result output)
    set(_dir "${CMAKE_CURRENT_BINARY_DIR}${CMAKE_FILES_DIRECTORY}/ForgeProbe")
    file(MAKE_DIRECTORY "${_dir}")
    file(WRITE "${_dir}/src.cxx" "${source}\n")
    set(_link "")
    if(CMAKE_REQUIRED_LINK_OPTIONS)
        list(APPEND _link LINK_OPTIONS ${CMAKE_REQUIRED_LINK_OPTIONS})
    endif()
    if(CMAKE_REQUIRED_LIBRARIES)
        list(APPEND _link LINK_LIBRARIES ${CMAKE_REQUIRED_LIBRARIES})
    endif()
    set(_includes "")
    set(_directories "")
    if(CMAKE_REQUIRED_INCLUDES)
        set(_includes "-DINCLUDE_DIRECTORIES:STRING=${CMAKE_REQUIRED_INCLUDES}")
    endif()
    if(CMAKE_REQUIRED_LINK_DIRECTORIES)
        set(_directories "-DLINK_DIRECTORIES:STRING=${CMAKE_REQUIRED_LINK_DIRECTORIES}")
    endif()
    if(NOT CMAKE_REQUIRED_QUIET)
        message(CHECK_START "Performing Test ${result}")
    endif()
    # Keep probe inputs local, but let the source-file signature build in
    # the top-level CMakeFiles/CMakeTmp. Nesting its generated files under
    # a consumer subdirectory can break MSVC resource compilation.
    try_compile(${result} "${CMAKE_BINARY_DIR}" "${_dir}/src.cxx"
        COMPILE_DEFINITIONS "-D${result}" ${CMAKE_REQUIRED_DEFINITIONS}
        ${_link}
        CMAKE_FLAGS "-DCOMPILE_DEFINITIONS:STRING=${CMAKE_REQUIRED_FLAGS}"
            "${_includes}" "${_directories}"
        OUTPUT_VARIABLE _log)
    set(${output} "${_log}" PARENT_SCOPE)
    if(${result})
        set(${result} 1 CACHE INTERNAL "Test ${result}")
        if(NOT CMAKE_REQUIRED_QUIET)
            message(CHECK_PASS "Success")
        endif()
    else()
        set(${result} "" CACHE INTERNAL "Test ${result}")
        if(NOT CMAKE_REQUIRED_QUIET)
            message(CHECK_FAIL "Failed")
        endif()
    endif()
endfunction()

function(_forge_probe_compile source result)
    # The same temporary variable can be used for distinct source strings.
    # Bind a rejection to the source as well as to both configuration keys.
    string(SHA256 _id "${result};${source}")
    set(_key "_FORGE_PROBE_DEPS_${_id}")
    _forge_probe_dependencies(_headers "${source}" "${result}")
    string(SHA256 _current "${_forge_active_probe_key};${CMAKE_TRY_COMPILE_TARGET_TYPE};${_headers}")
    if(_headers AND "${${_key}}" STREQUAL "reject:${_current}")
        set(${result} "" CACHE INTERNAL "Test ${result}")
        return()
    endif()
    # Without a scanner, retain the original positive-only policy. The key
    # still binds the outer fingerprint, target type, source and result name.
    # Program probes force a new link by clearing the named result first.
    # Keep accept: reserved for proof that a dependency scan succeeded.
    if(_headers_outer_only)
        set(_positive "fallback:${_current}")
    else()
        set(_positive "accept:${_current}")
    endif()
    if((_headers OR _headers_outer_only) AND "${${_key}}" STREQUAL _positive AND ${result})
        return()
    endif()
    unset(${_key} CACHE)
    unset(${result} CACHE)
    if(_headers AND _headers_missing)
        set(${result} "" CACHE INTERNAL "Test ${result}")
        return()
    endif()
    _forge_try_probe("${source}" ${result} _log)
    # Only remember a source-level compiler rejection. Never turn a failed
    # launch, resource failure, or link error into a feature decision.
    if(${result} AND (_headers OR _headers_outer_only))
        set(${_key} "${_positive}" CACHE INTERNAL "CC Forge dependencies for ${result}")
    elseif(_headers AND NOT ${result})
        _forge_language_rejection(_rejected "${source}" "${_log}")
        if(_rejected)
            set(${_key} "reject:${_current}" CACHE INTERNAL "CC Forge dependencies for ${result}")
        endif()
    endif()
endfunction()
