cmake_minimum_required(VERSION 3.15)
project(win_c_ocr)

set(CMAKE_C_STANDARD 11)

set(ORT_DIR ${CMAKE_SOURCE_DIR}/third_party/onnxruntime)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin)



add_subdirectory(src)
add_subdirectory(example)