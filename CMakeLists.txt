cmake_minimum_required(VERSION 3.15)
project(ak_ocr LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(ORT_DIR ${CMAKE_SOURCE_DIR}/third_party/onnxruntime)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin)



add_subdirectory(src)
add_subdirectory(example)

option(AK_OCR_BUILD_DESKTOP "Build the Qt desktop application when Qt is available" ON)
if(AK_OCR_BUILD_DESKTOP AND WIN32)
  find_package(Qt6 6.5 QUIET COMPONENTS Widgets)
  if(TARGET Qt6::Widgets)
    add_subdirectory(src/desktop)
  else()
    message(STATUS "Qt 6 Widgets not found. Set CMAKE_PREFIX_PATH to a Qt SDK built for this compiler.")
  endif()
endif()
