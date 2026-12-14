# Configure-only controls. A link through an interface does not carry the object.
add_executable(app ../main.cpp)
add_library(resident SHARED ../private_library.cpp)
add_library(intermediate STATIC ../private_library.cpp)
add_library(plugin MODULE ../private_library.cpp)
add_library(forwarder INTERFACE)
target_link_libraries(app PRIVATE forge::std_parallel_scheduler)
target_link_libraries(resident PRIVATE forge::std_parallel_scheduler)
target_link_libraries(forwarder INTERFACE forge::std_parallel_scheduler)
target_link_libraries(intermediate PRIVATE forge::std)
target_link_libraries(plugin PRIVATE forge::std forwarder
    "$<0:unused;forge::std_parallel_scheduler;also_unused>")
