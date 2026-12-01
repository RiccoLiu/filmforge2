
add_executable(ff_tests ff_tests.cpp)
target_link_libraries(ff_tests PRIVATE ff_core)

add_test(NAME ff_unit_tests COMMAND ff_tests)

if(TARGET ff_app AND TARGET Qt6::QOffscreenIntegrationPlugin)
  set(app_test_dir "${CMAKE_CURRENT_BINARY_DIR}/app/$<CONFIG>")
  add_library(ff_test_camera MODULE ff_test_camera.cpp)
  target_link_libraries(ff_test_camera PRIVATE ff_device)
  set_target_properties(ff_test_camera PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${app_test_dir}/plugins"
    RUNTIME_OUTPUT_DIRECTORY "${app_test_dir}/plugins")

  add_executable(ff_app_tests ff_app_tests.cpp ../app/src/MainWindow.cpp ../app/src/DeviceWorker.cpp)
  target_include_directories(ff_app_tests PRIVATE ../app/src)
  target_link_libraries(ff_app_tests PRIVATE ff_device Qt6::Widgets)
  set_target_properties(ff_app_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${app_test_dir}")
  add_dependencies(ff_app_tests ff_test_camera)

  add_test(NAME ff_app_workflow
    COMMAND ff_app_tests -platform offscreen "$<TARGET_FILE:ff_test_camera>")
  set_tests_properties(ff_app_workflow PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM_PLUGIN_PATH=$<TARGET_FILE_DIR:Qt6::QOffscreenIntegrationPlugin>"
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:ff_device>;PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Widgets>")
endif()
