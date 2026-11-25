
add_executable(ff_tests ff_tests.cpp)
target_link_libraries(ff_tests PRIVATE ff_core)

add_test(NAME ff_unit_tests COMMAND ff_tests)
