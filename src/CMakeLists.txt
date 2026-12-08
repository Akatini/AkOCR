# 获取当前目录下的所有源文件
file(GLOB SRCS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/*/*.cpp"
)

add_executable(ak_ocr ${SRCS}) # 可执行目标

target_include_directories(ak_ocr PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${ORT_DIR}/include"
    "${CMAKE_SOURCE_DIR}/third_party"
)
target_include_directories(ak_ocr PRIVATE ${CMAKE_SOURCE_DIR}/third_party) # 外部库
target_link_libraries(ak_ocr PRIVATE ${ORT_DIR}/lib/onnxruntime.lib)

add_custom_command(TARGET ak_ocr POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  ${ORT_DIR}/lib/onnxruntime.dll $<TARGET_FILE_DIR:ak_ocr>)


