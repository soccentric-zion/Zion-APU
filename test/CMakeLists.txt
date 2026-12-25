find_package(GTest QUIET)
if(NOT GTest_FOUND AND ZION_APU_FETCH_DEPS)
  include(FetchContent)
  FetchContent_Declare(googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.14.0)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)
elseif(NOT GTest_FOUND)
  message(FATAL_ERROR "GoogleTest not found (install libgtest-dev or enable ZION_APU_FETCH_DEPS)")
endif()

add_executable(zion_apu_tests
  test_codec.cpp test_config.cpp test_link_monitor.cpp test_remoteproc_failover.cpp test_misc.cpp test_daemon.cpp test_ipc.cpp)
target_link_libraries(zion_apu_tests PRIVATE zion::apu_lib GTest::gtest GTest::gtest_main)
# tests deliberately use looser warnings than the library (gtest macros, structured bindings)
target_compile_options(zion_apu_tests PRIVATE -Wall -Wextra)
if(ZION_APU_SANITIZE)
  target_compile_options(zion_apu_tests PRIVATE -fsanitize=address,undefined)
  target_link_options(zion_apu_tests PRIVATE -fsanitize=address,undefined)
endif()
if(ZION_APU_COVERAGE)
  target_compile_options(zion_apu_tests PRIVATE --coverage)
  target_link_options(zion_apu_tests PRIVATE --coverage)
endif()

include(GoogleTest)
gtest_discover_tests(zion_apu_tests DISCOVERY_TIMEOUT 30 PROPERTIES TIMEOUT 60)

# End-to-end against the RPU protocol engine running on the host (Zion-RPU's zion-rpu-sim).
set(ZION_APU_RPU_SIM "" CACHE FILEPATH "Path to zion-rpu-sim to enable the end-to-end test")
add_test(NAME e2e_sim COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/e2e_sim.sh
         $<TARGET_FILE:zion-apud> $<TARGET_FILE:zion-apuctl> "${ZION_APU_RPU_SIM}")
set_tests_properties(e2e_sim PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 90)

# End-to-end IPC benchmark app test against Zion-RPU's host ipc simulator.
set(ZION_APU_IPC_SIM "" CACHE FILEPATH "Path to zion-rpu-ipc-sim to enable the IPC end-to-end test")
add_test(NAME e2e_ipc COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/e2e_ipc.sh
         $<TARGET_FILE:zion-ipc> "${ZION_APU_IPC_SIM}")
set_tests_properties(e2e_ipc PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 90)
