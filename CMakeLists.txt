cmake_minimum_required(VERSION 3.25)
project(FilmForge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

if(MSVC)
  add_compile_options(/utf-8 /W4 /permissive-)
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
endif()

option(FILMFORGE_BUILD_APP "Build the Qt6 desktop application" ON)
option(FILMFORGE_BUILD_CLI "Build the headless batch CLI" OFF)
option(FILMFORGE_BUILD_TESTS "Build unit tests" ON)
option(FILMFORGE_BUILD_PIPELINE "Build pipeline" ON)

if(FILMFORGE_BUILD_APP)
  set(FILMFORGE_BUILD_PIPELINE ON CACHE BOOL "Build pipeline" FORCE)
endif()

add_subdirectory(core)

if(FILMFORCE_BUILD_CLI)
  add_subdirectory(cli)
endif()

if(FILMFORGE_BUILD_PIPELINE)
  find_package(Qt6 6.8 QUIET COMPONENTS Core Widgets OpenGLWidgets)
  if(Qt6_FOUND)
    set(CMAKE_AUTOMOC ON)
    add_subdirectory(plugins)
    add_subdirectory(pipeline)
  else()
    message(STATUS "Qt 未找到，仅构建核心、命令行与测试")
  endif()
endif()

if(FILMFORGE_BUILD_APP)
  # add_subdirectory(storage)
  add_subdirectory(app)
endif()

if(FILMFORGE_BUILD_TESTS)
  enable_testing()      # 开启 CTest 测试功能
  add_subdirectory(tests)
endif()

set(CPACK_GENERATOR ZIP) # 设置 CPACK 打包成 ZIP 格式
install(FILES LICENSE LICENSES.md DESTINATION share/licenses) # DESTINATION：安装到相对路径 CMAKE_INSTALL_PREFIX 

if(MSVC)
  set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin)
  include(InstallRequiredSystemLibraries)
endif()

include(CPack)


