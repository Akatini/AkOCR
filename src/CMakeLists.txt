# 收集 src 下各模块的实现，main.cpp 单独作为应用入口。
file(GLOB SRCS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*/*.cpp"
)
list(FILTER SRCS EXCLUDE REGEX "/(translation|desktop|net)/[^/]+$")

add_library(ak_ocr_lib STATIC ${SRCS})
find_package(Threads REQUIRED)
include(FetchContent)
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
if(NOT TARGET yaml-cpp::yaml-cpp)
  set(YAML_BUILD_SHARED_LIBS OFF)
  set(YAML_CPP_BUILD_TOOLS OFF)
  set(YAML_CPP_BUILD_TESTS OFF)
  set(YAML_CPP_INSTALL OFF)
  FetchContent_Declare(yaml-cpp
    URL https://codeload.github.com/jbeder/yaml-cpp/tar.gz/refs/tags/yaml-cpp-0.9.0
    URL_HASH SHA256=25cb043240f828a8c51beb830569634bc7ac603978e0f69d6b63558dadefd49a
  )
  FetchContent_MakeAvailable(yaml-cpp)
endif()
if(NOT TARGET nlohmann_json::nlohmann_json)
  set(JSON_BuildTests OFF)
  set(JSON_Install OFF)
  FetchContent_Declare(nlohmann_json
    URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.12.0
    URL_HASH SHA256=4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187
  )
  FetchContent_MakeAvailable(nlohmann_json)
endif()

add_library(ak_net_lib STATIC net/https.cpp net/base64.cpp net/model_api.cpp net/tencent_tc3.cpp)
target_include_directories(ak_net_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ak_net_lib PRIVATE nlohmann_json::nlohmann_json winhttp bcrypt crypt32)

add_subdirectory(translation)

target_include_directories(ak_ocr_lib
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${ORT_DIR}/include" "${CMAKE_SOURCE_DIR}/third_party"
)
target_link_libraries(ak_ocr_lib PRIVATE
    "${ORT_DIR}/lib/onnxruntime.lib" Threads::Threads yaml-cpp::yaml-cpp
    nlohmann_json::nlohmann_json ak_translation_lib ak_net_lib)
if(WIN32)
  target_link_libraries(ak_ocr_lib PRIVATE dxgi gdiplus ole32)
endif()

add_executable(ak_ocr main.cpp)
target_link_libraries(ak_ocr PRIVATE ak_ocr_lib)
if(MINGW)
  target_link_options(ak_ocr PRIVATE -municode)
endif()

add_custom_command(TARGET ak_ocr POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  ${ORT_DIR}/lib/onnxruntime.dll $<TARGET_FILE_DIR:ak_ocr>)


