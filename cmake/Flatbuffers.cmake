# Locate (or fetch) FlatBuffers and generate C++ (object API) from the zion-link schema.
#
#   zion_apu_generate_schema(<schema.fbs>)  ->  target zion_link_schema (INTERFACE)
#
# Cross builds (Yocto): pass the host compiler with -DFLATC_EXECUTABLE=<flatbuffers-native>/flatc
# and let find_package() locate the target headers.

function(zion_apu_generate_schema schema)
  get_filename_component(_name ${schema} NAME_WE)
  set(_gen_dir ${CMAKE_CURRENT_BINARY_DIR}/generated)
  file(MAKE_DIRECTORY ${_gen_dir})

  if(NOT FLATC_EXECUTABLE)
    find_program(FLATC_EXECUTABLE flatc)
  endif()
  find_path(FLATBUFFERS_INCLUDE_DIR flatbuffers/flatbuffers.h)

  if((NOT FLATC_EXECUTABLE OR NOT FLATBUFFERS_INCLUDE_DIR) AND ZION_APU_FETCH_DEPS)
    include(FetchContent)
    set(FLATBUFFERS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(FLATBUFFERS_INSTALL OFF CACHE BOOL "" FORCE)
    set(FLATBUFFERS_BUILD_FLATLIB OFF CACHE BOOL "" FORCE)
    set(FLATBUFFERS_BUILD_FLATHASH OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(flatbuffers
      GIT_REPOSITORY https://github.com/google/flatbuffers.git
      GIT_TAG        v24.3.25)
    FetchContent_MakeAvailable(flatbuffers)
    set(_cmd $<TARGET_FILE:flatc>)
    set(_dep flatc)
    set(_inc ${flatbuffers_SOURCE_DIR}/include)
  elseif(FLATC_EXECUTABLE AND FLATBUFFERS_INCLUDE_DIR)
    set(_cmd ${FLATC_EXECUTABLE})
    set(_dep "")
    set(_inc ${FLATBUFFERS_INCLUDE_DIR})
  else()
    message(FATAL_ERROR "flatc/flatbuffers not found. Install them, pass -DFLATC_EXECUTABLE, "
                        "or leave ZION_APU_FETCH_DEPS=ON.")
  endif()

  set(_out ${_gen_dir}/${_name}_generated.h)
  add_custom_command(
    OUTPUT ${_out}
    COMMAND ${_cmd} --cpp --gen-object-api --scoped-enums -o ${_gen_dir} ${schema}
    DEPENDS ${schema} ${_dep}
    COMMENT "flatc: generating C++ from ${_name}.fbs"
    VERBATIM)
  add_custom_target(zion_link_schema_gen DEPENDS ${_out})

  add_library(zion_link_schema INTERFACE)
  add_dependencies(zion_link_schema zion_link_schema_gen)
  target_include_directories(zion_link_schema SYSTEM INTERFACE ${_gen_dir} ${_inc})
endfunction()
