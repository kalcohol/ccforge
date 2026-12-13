find_package(CCForge CONFIG REQUIRED PATHS "${forge_modules}" NO_DEFAULT_PATH)
get_target_property(shadow forge::std INTERFACE_INCLUDE_DIRECTORIES)
if(NOT CCForge_CONFIG STREQUAL "${forge_modules}/CCForgeConfig.cmake"
        OR NOT FORGE_BACKPORT_DIR STREQUAL "${CCFORGE_PREFIX}/share/ccforge/backport"
        OR (FORGE_NEEDS_BACKPORT AND NOT shadow STREQUAL FORGE_BACKPORT_DIR)
        OR TARGET forge_std)
    message(FATAL_ERROR "Expected the relocated standard-only package at ${CCFORGE_PREFIX}")
endif()
