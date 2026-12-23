# Shared by the source and relocated package consumer projects.
if(NOT TARGET forge::recipes)
    message(FATAL_ERROR "Expected the optional forge::recipes target")
endif()
get_target_property(_root forge::recipes INTERFACE_INCLUDE_DIRECTORIES)
add_executable(ccforge_recipe)
target_link_libraries(ccforge_recipe PRIVATE forge::recipes)

add_executable(ccforge_copied_recipe)
target_compile_definitions(ccforge_copied_recipe PRIVATE CCFORGE_COPIED_RECIPE)
target_link_libraries(ccforge_copied_recipe PRIVATE forge::forge)

# Each translation unit sees its own recipe first. In the copied build, put
# just that header next to the source, without a shared recipe include path.
set_target_properties(ccforge_recipe ccforge_copied_recipe PROPERTIES UNITY_BUILD OFF)
foreach(_header IN ITEMS execution/async_drain execution/bounded_pipeline execution/bounded_unordered
                         io/line_protocol io/read_ahead io/frame16)
    get_filename_component(_name "${_header}" NAME)
    set(_source "${CMAKE_CURRENT_LIST_DIR}/recipe_${_name}.cpp")
    set(_copy "${CMAKE_CURRENT_BINARY_DIR}/copied/${_name}")
    configure_file("${_root}/forge/recipes/${_header}.hpp" "${_copy}/local_recipe.hpp" COPYONLY)
    configure_file("${_source}" "${_copy}/recipe_${_name}.cpp" COPYONLY)
    target_sources(ccforge_recipe PRIVATE "${_source}")
    target_sources(ccforge_copied_recipe PRIVATE "${_copy}/recipe_${_name}.cpp")
endforeach()
