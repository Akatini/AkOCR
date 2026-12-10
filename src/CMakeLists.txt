# 收集 src 下各模块的实现，main.cpp 单独作为应用入口。
file(GLOB SRCS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*/*.cpp"
)

add_library(ak_ocr_lib STATIC ${SRCS})
find_package(Threads REQUIRED)

target_include_directories(ak_ocr_lib
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${ORT_DIR}/include" "${CMAKE_SOURCE_DIR}/third_party"
)
target_link_libraries(ak_ocr_lib PRIVATE "${ORT_DIR}/lib/onnxruntime.lib" Threads::Threads)
if(WIN32)
  target_link_libraries(ak_ocr_lib PRIVATE dxgi)
endif()

add_executable(ak_ocr main.cpp)
target_link_libraries(ak_ocr PRIVATE ak_ocr_lib)

add_custom_command(TARGET ak_ocr POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  ${ORT_DIR}/lib/onnxruntime.dll $<TARGET_FILE_DIR:ak_ocr>)


