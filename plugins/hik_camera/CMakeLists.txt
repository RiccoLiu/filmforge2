if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "随项目提供的海康 MVS SDK 需要 Windows x64 和 MSVC")
endif()

add_library(ff_hik_camera MODULE hik_camera.cpp)
target_include_directories(ff_hik_camera SYSTEM PRIVATE include)
target_link_libraries(ff_hik_camera PRIVATE ff_device "${CMAKE_CURRENT_SOURCE_DIR}/lib/MvCameraControl.lib")
set_target_properties(ff_hik_camera PROPERTIES
  LIBRARY_OUTPUT_DIRECTORY "${plugin_root}/plugins/$<0:>"
  RUNTIME_OUTPUT_DIRECTORY "${plugin_root}/plugins/$<0:>")
install(TARGETS ff_hik_camera LIBRARY DESTINATION bin/plugins RUNTIME DESTINATION bin/plugins)
