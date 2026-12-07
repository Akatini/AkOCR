cmake_minimum_required(VERSION 3.15)
project(win_c_ocr)

set(CMAKE_C_STANDARD 11)

set(ORT_DIR ${CMAKE_SOURCE_DIR}/third_party/onnxruntime)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin)

add_executable(win_c_ocr src/main.c) # 可执行目标

target_include_directories(win_c_ocr PRIVATE ${ORT_DIR}/include)
target_link_libraries(win_c_ocr PRIVATE ${ORT_DIR}/lib/onnxruntime.lib)

add_custom_command(TARGET win_c_ocr POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  ${ORT_DIR}/lib/onnxruntime.dll $<TARGET_FILE_DIR:win_c_ocr>)