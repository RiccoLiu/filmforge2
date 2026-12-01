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

# 把海康 MVS 运行时（MvCameraControl.dll 及其依赖、.cti 传输层）整体拷到 ff_app
# 所在目录，插件加载不再依赖安装器写入系统 PATH 的 MVS 目录
# set(MVS_RUNTIME_DIR "" CACHE PATH "海康 MVS 运行时目录（Runtime/Win64_x64）")
# if(NOT MVS_RUNTIME_DIR)
#   foreach(_candidate
#       "C:/Program Files (x86)/Common Files/MVS/Runtime/Win64_x64"
#       "C:/Program Files (x86)/MVS/Runtime/Win64")
#     if(EXISTS "${_candidate}/MvCameraControl.dll")
#       set(MVS_RUNTIME_DIR "${_candidate}")
#       break()
#     endif()
#   endforeach()
# endif()

# if(MVS_RUNTIME_DIR AND TARGET ff_app)
#   add_custom_command(TARGET ff_hik_camera POST_BUILD
#     COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
#       "${MVS_RUNTIME_DIR}" "$<TARGET_FILE_DIR:ff_app>")
#   message(STATUS "海康 MVS 运行时目录: ${MVS_RUNTIME_DIR}")
# else()
#   message(STATUS "未找到海康 MVS 运行时，插件将依赖系统 PATH")
# endif()
