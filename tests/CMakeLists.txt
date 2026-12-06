add_executable(ps_tests test_main.cpp)
target_link_libraries(ps_tests PRIVATE ps_core)
add_test(NAME unit COMMAND ps_tests)
