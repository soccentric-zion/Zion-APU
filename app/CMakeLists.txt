add_executable(zion-apud main.cpp)
target_link_libraries(zion-apud PRIVATE zion::apu_lib)
zion_apu_set_warnings(zion-apud)

add_executable(zion-apuctl ctl.cpp)
zion_apu_set_warnings(zion-apuctl)

install(TARGETS zion-apud zion-apuctl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
