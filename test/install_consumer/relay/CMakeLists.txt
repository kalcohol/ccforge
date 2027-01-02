# Use the same subset of function_ref as the standard runtime tests.
if(NOT (FORGE_HAS_FUNCTION_REF_BACKPORT OR
        (FORGE_FUNCTION_REF_PARTIAL AND FORGE_FUNCTION_REF_COMMON)))
    file(WRITE "${CMAKE_BINARY_DIR}/relay.txt" "UNAVAILABLE\n")
    return()
endif()

foreach(kind IN ITEMS STATIC SHARED)
    add_library(relay_${kind} ${kind} relay.cpp)
    target_link_libraries(relay_${kind} PUBLIC ccforge_install_std_exported_consumer)
    install(TARGETS relay_${kind} EXPORT CCForgeInstallConsumerTargets
        RUNTIME DESTINATION bin LIBRARY DESTINATION lib ARCHIVE DESTINATION lib
        INCLUDES DESTINATION include)
endforeach()
set_target_properties(relay_SHARED PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
install(FILES relay.hpp DESTINATION include)
install(FILES CCForgeInstallConsumerConfig.cmake DESTINATION lib/cmake/CCForgeInstallConsumer)
file(WRITE "${CMAKE_BINARY_DIR}/relay.txt" "ENABLED\n")
