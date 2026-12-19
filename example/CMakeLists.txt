# 获取当前目录下的所有源文件
file(GLOB SRCS ${CMAKE_CURRENT_SOURCE_DIR}/testort.cpp)

add_executable(testort ${SRCS}) # 可执行目标

target_include_directories(testort PRIVATE ${ORT_DIR}/include)
target_link_libraries(testort PRIVATE ${ORT_DIR}/lib/onnxruntime.lib)

add_custom_command(TARGET testort POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  ${ORT_DIR}/lib/onnxruntime.dll $<TARGET_FILE_DIR:testort>)

add_executable(ocr_benchmark ocr_benchmark.cpp)
target_link_libraries(ocr_benchmark PRIVATE ak_ocr_lib)

add_custom_command(TARGET ocr_benchmark POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${ORT_DIR}/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:ocr_benchmark>")

add_executable(tencent_ocr_example tencent_ocr.cpp)
target_link_libraries(tencent_ocr_example PRIVATE ak_ocr_lib)

add_custom_command(TARGET tencent_ocr_example POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${ORT_DIR}/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:tencent_ocr_example>")

add_executable(multimodal_ocr_example multimodal_ocr.cpp)
target_link_libraries(multimodal_ocr_example PRIVATE ak_ocr_lib)

add_custom_command(TARGET multimodal_ocr_example POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${ORT_DIR}/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:multimodal_ocr_example>")

add_executable(ocr_deskew_example ocr_deskew.cpp)
target_include_directories(ocr_deskew_example PRIVATE "${ORT_DIR}/include" "${CMAKE_SOURCE_DIR}/third_party")
target_link_libraries(ocr_deskew_example PRIVATE ak_ocr_lib)

add_custom_command(TARGET ocr_deskew_example POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${ORT_DIR}/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:ocr_deskew_example>")

add_executable(image_text_edit_example image_text_edit.cpp)
target_include_directories(image_text_edit_example PRIVATE "${CMAKE_SOURCE_DIR}/third_party")
target_link_libraries(image_text_edit_example PRIVATE ak_ocr_lib)

add_custom_command(TARGET image_text_edit_example POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${ORT_DIR}/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:image_text_edit_example>")

add_executable(local_translation_example local_translation_test.cpp)
target_link_libraries(local_translation_example PRIVATE ak_translation_lib)
if(MSVC)
  target_compile_options(local_translation_example PRIVATE /utf-8)
endif()

add_executable(ocr_translate_example ocr_translate.cpp)
target_link_libraries(ocr_translate_example PRIVATE ak_ocr_lib ak_translation_lib)

add_executable(translation_batch_benchmark translation_batch_benchmark.cpp)
target_link_libraries(translation_batch_benchmark PRIVATE ak_ocr_lib ak_translation_lib)
if(MSVC)
  target_compile_options(translation_batch_benchmark PRIVATE /utf-8)
endif()
add_custom_command(TARGET translation_batch_benchmark POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${ORT_DIR}/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:translation_batch_benchmark>")

add_custom_command(TARGET ocr_translate_example POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${ORT_DIR}/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:ocr_translate_example>")

if(MINGW)
  foreach(example_target IN ITEMS image_text_edit_example tencent_ocr_example multimodal_ocr_example
                                  local_translation_example ocr_translate_example translation_batch_benchmark)
    target_link_options(${example_target} PRIVATE -municode)
  endforeach()
endif()

if(TARGET ak_ocr_desktop_ui)
  add_executable(ak_ocr_desktop_test desktop_test.cpp)
  target_link_libraries(ak_ocr_desktop_test PRIVATE ak_ocr_desktop_ui Qt6::Network)
endif()
