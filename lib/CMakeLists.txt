add_library(zion_apu_lib STATIC
  src/logger.cpp src/config.cpp src/codec.cpp src/link_monitor.cpp src/metrics.cpp src/sdnotify.cpp
  src/transport.cpp src/remoteproc.cpp src/failover.cpp src/control.cpp src/daemon.cpp)
add_library(zion::apu_lib ALIAS zion_apu_lib)
target_include_directories(zion_apu_lib PUBLIC include)
target_link_libraries(zion_apu_lib PUBLIC zion_link_schema)
target_compile_definitions(zion_apu_lib PUBLIC
  ZION_APU_VERSION="${PROJECT_VERSION}" ZION_APU_BUILD_ID="${ZION_APU_BUILD_ID}")
zion_apu_set_warnings(zion_apu_lib)
