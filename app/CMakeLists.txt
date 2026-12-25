add_executable(zion-apud main.cpp)
target_link_libraries(zion-apud PRIVATE zion::apu_lib)
zion_apu_set_warnings(zion-apud)

add_executable(zion-apuctl ctl.cpp)
zion_apu_set_warnings(zion-apuctl)

add_executable(zion-ipc ipc_main.cpp)
target_link_libraries(zion-ipc PRIVATE zion::apu_lib)
zion_apu_set_warnings(zion-ipc)

install(TARGETS zion-apud zion-apuctl zion-ipc RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
