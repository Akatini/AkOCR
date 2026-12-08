# 获取当前目录下的所有源文件
file(GLOB SRCS ${CMAKE_CURRENT_SOURCE_DIR}/*.c)

add_executable(win_c_ocr ${SRCS}) # 可执行目标

target_include_directories(win_c_ocr PRIVATE ${ORT_DIR}/include)
target_include_directories(win_c_ocr PRIVATE ${CMAKE_SOURCE_DIR}/third_party) # 外部库
target_link_libraries(win_c_ocr PRIVATE ${ORT_DIR}/lib/onnxruntime.lib)

add_custom_command(TARGET win_c_ocr POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  ${ORT_DIR}/lib/onnxruntime.dll $<TARGET_FILE_DIR:win_c_ocr>)