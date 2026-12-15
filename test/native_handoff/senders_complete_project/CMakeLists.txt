cmake_minimum_required(VERSION 3.20)

project(forge_senders_complete_probe LANGUAGES CXX)

if(NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 23)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Compile the COMPLETE probe against an independently maintained,
# current-shaped synthetic native surface. Do not use Forge's backport here:
# that would make the probe prove itself.
set(surface_include "${CMAKE_CURRENT_SOURCE_DIR}/complete_include")
if(SENDERS_CASE MATCHES "^(complete|literal_wait|missing_wait)$")
    # Change only the body-level requirement, in place at a fixed include path.
    file(READ "${surface_include}/execution" header)
    if(SENDERS_CASE STREQUAL "literal_wait")
        string(REPLACE "wait_available = true" [=[wait_available = requires(const Sender& s) {
            execution::get_completion_domain<execution::set_value_t>(
                execution::get_env(s), execution::env<>{});
        }]=] header "${header}")
    elseif(SENDERS_CASE STREQUAL "missing_wait")
        string(REPLACE "wait_available = true" "wait_available = false" header "${header}")
    endif()
    set(vendor "${CMAKE_CURRENT_BINARY_DIR}/vendor")
    file(MAKE_DIRECTORY "${vendor}")
    foreach(name IN ITEMS stop_token version)
        configure_file("${surface_include}/${name}" "${vendor}/${name}" COPYONLY)
    endforeach()
    file(WRITE "${vendor}/execution" "${header}")
    set(surface_include "${vendor}")
endif()
set(CMAKE_REQUIRED_INCLUDES "${surface_include}")
if(SENDERS_CASE STREQUAL "missing_scheduler_allocator")
    set(fixture_variant FORGE_TEST_OMIT_SCHEDULER_ALLOCATOR)
elseif(SENDERS_CASE MATCHES "^(legacy_signatures|runtime_signatures|missing_fallback|missing_dependency)$")
    string(TOUPPER "FORGE_TEST_${SENDERS_CASE}" fixture_variant)
endif()
if(fixture_variant)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -D${fixture_variant})
endif()
set(FORGE_ENABLE_FORGE_IO OFF CACHE STRING "" FORCE)
include("${FORGE_ROOT_DIR}/forge.cmake")

add_executable(senders_complete_consumer main.cpp)
target_link_libraries(senders_complete_consumer PRIVATE forge::std)
set(fixture_targets senders_complete_consumer)
if(FORGE_ENABLE_EXTENSIONS)
    include("${FORGE_ROOT_DIR}/test/TestOwner.cmake")
    _forge_test_owner(forge_fixture_owner OWNER FORGE)
    add_executable(forge_senders_complete_consumer
        "${FORGE_ROOT_DIR}/test/forge/compile/native_handoff_any_stop_token.cpp")
    target_link_libraries(forge_senders_complete_consumer PRIVATE ${forge_fixture_owner})
    list(APPEND fixture_targets forge_senders_complete_consumer)
endif()
foreach(fixture_target IN LISTS fixture_targets)
    target_include_directories(${fixture_target} BEFORE PRIVATE
        "${FORGE_BACKPORT_DIR}"
        "${surface_include}")
    if(fixture_variant)
        target_compile_definitions(${fixture_target} PRIVATE ${fixture_variant} FORGE_TEST_PARTIAL_SENDERS)
    endif()
endforeach()

add_custom_target(run_senders_consumer COMMAND senders_complete_consumer)
