# Shared by the source and relocated package consumer projects.
if(NOT TARGET forge::recipes)
    message(FATAL_ERROR "Expected the optional forge::recipes target")
endif()
get_target_property(_root forge::recipes INTERFACE_INCLUDE_DIRECTORIES)
foreach(_header IN ITEMS execution/async_drain execution/bounded_pipeline execution/bounded_unordered
                         io/line_protocol io/read_ahead)
    if(NOT EXISTS "${_root}/forge/recipes/${_header}.hpp")
        message(FATAL_ERROR "Missing recipe: ${_header}")
    endif()
endforeach()

add_executable(ccforge_recipe "${CMAKE_CURRENT_LIST_DIR}/recipe.cpp")
target_link_libraries(ccforge_recipe PRIVATE forge::recipes)

configure_file("${_root}/forge/recipes/io/line_protocol.hpp" local_line.hpp COPYONLY)
add_executable(ccforge_copied_recipe "${CMAKE_CURRENT_LIST_DIR}/recipe.cpp")
target_include_directories(ccforge_copied_recipe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(ccforge_copied_recipe PRIVATE CCFORGE_COPIED_RECIPE)
target_link_libraries(ccforge_copied_recipe PRIVATE forge::forge)
