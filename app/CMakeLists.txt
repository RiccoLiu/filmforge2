add_executable(ff_app WIN32 src/main.cpp src/MainWindow.cpp src/DeviceWorker.cpp)
target_link_libraries(ff_app PRIVATE ff_device Qt6::Widgets Qt6::OpenGLWidgets)

if(TARGET ff_hik_camera)
  add_dependencies(ff_app ff_hik_camera)
endif()
install(TARGETS ff_app RUNTIME DESTINATION bin)
if(WIN32)
  foreach(config Debug Release RelWithDebInfo MinSizeRel)
    if(config STREQUAL "Debug")
      set(prefix "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug")
      set(suffix d)
    else()
      set(prefix "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
      set(suffix "")
    endif()
    set(platform "${prefix}/Qt6/plugins/platforms/qwindows${suffix}.dll")
    if(EXISTS "${platform}")
      install(FILES "${platform}" DESTINATION bin/platforms CONFIGURATIONS ${config})
    endif()
  endforeach()
  add_custom_command(TARGET ff_app POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ff_app>/platforms"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/$<$<CONFIG:Debug>:debug/>Qt6/plugins/platforms/qwindows$<$<CONFIG:Debug>:d>.dll"
    "$<TARGET_FILE_DIR:ff_app>/platforms")
  install(DIRECTORY "$<TARGET_FILE_DIR:ff_app>/" DESTINATION bin FILES_MATCHING PATTERN "*.dll" PATTERN "CMakeFiles" EXCLUDE PATTERN "ff_app_autogen" EXCLUDE PATTERN "plugins" EXCLUDE)
endif()
