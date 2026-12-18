# Local development only. Load with -DCMAKE_PROJECT_CCForge_INCLUDE=<this file>.
# Setting CMAKE_CXX_COMPILER_LAUNCHER globally would also change how our
# stand-aside probes check header dependencies, including missing headers.
include_guard(GLOBAL)
if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR
        OR NOT CMAKE_GENERATOR MATCHES "^(Ninja|Unix Makefiles)$")
    message(FATAL_ERROR "Use the development cache in a top-level Ninja or Makefiles build")
endif()
find_program(FORGE_DEV_CCACHE ccache REQUIRED)

function(_forge_cache_targets dir)
    get_property(_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_target IN LISTS _targets)
        get_target_property(_kind "${_target}" TYPE)
        get_target_property(_launcher "${_target}" CXX_COMPILER_LAUNCHER)
        if(_kind MATCHES "^(EXECUTABLE|STATIC_LIBRARY|OBJECT_LIBRARY|SHARED_LIBRARY)$" AND NOT _launcher)
            set_property(TARGET "${_target}" PROPERTY CXX_COMPILER_LAUNCHER
                "${CMAKE_COMMAND}" -E env CCACHE_NODIRECT=1 CCACHE_COMPILERCHECK=content "${FORGE_DEV_CCACHE}")
        endif()
    endforeach()
    get_property(_children DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    foreach(_child IN LISTS _children)
        file(RELATIVE_PATH _relative "${CMAKE_SOURCE_DIR}" "${_child}")
        if(_relative MATCHES "^(test|example)(/|$)")
            _forge_cache_targets("${_child}")
        endif()
    endforeach()
endfunction()

# Only attach the launcher after all configure-time probes have run.
cmake_language(DEFER CALL _forge_cache_targets "${CMAKE_SOURCE_DIR}")
