

add_library(ff_device SHARED include/device.hpp include/plugin_manager.h src/plugin_manager.cpp src/device.cpp)
target_include_directories(ff_device PUBLIC include)
target_compile_definitions(ff_device PRIVATE FF_API_BUILD)
target_link_libraries(ff_device PUBLIC ff_core Qt6::Core)

install(TARGETS ff_device RUNTIME DESTINATION bin LIBRARY DESTINATION lib)

# 是否是多配置生成器，比如: visual studio
get_property(multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
set(plugin_root "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
if(multi)
  string(APPEND plugin_root "/$<CONFIG>")
endif()

add_subdirectory(hik_camera)
