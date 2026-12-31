add_library(ak_ocr_desktop_ui STATIC capture_color_picker.cpp capture_overlay.cpp capture_panel.cpp capture_shortcut.cpp
    desktop_app.cpp desktop_jobs.cpp desktop_magnifier.cpp desktop_settings.cpp desktop_settings_dialog.cpp
    image_selection_window.cpp image_windows.cpp result_window.cpp selection_translation.cpp task_availability.cpp translation_service.cpp
    desktop_theme.cpp desktop_toolbar.cpp startup_settings.cpp window_pin_button.cpp yaml_editor_dialog.cpp zoomable_text_edit.cpp)
set_target_properties(ak_ocr_desktop_ui PROPERTIES AUTOMOC ON)
target_include_directories(ak_ocr_desktop_ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(ak_ocr_desktop_ui PUBLIC Qt6::Widgets ak_ocr_lib PRIVATE Qt6::Network user32 gdi32 dwmapi)
enable_language(RC)
add_executable(ak_ocr_desktop WIN32 main.cpp app_icon.rc)
set_target_properties(ak_ocr_desktop PROPERTIES OUTPUT_NAME "AkOCR")
set_property(SOURCE app_icon.rc APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/app_icon.ico")
target_link_libraries(ak_ocr_desktop PRIVATE ak_ocr_desktop_ui)
set(config_defaults "${PROJECT_SOURCE_DIR}/config/ocr.yaml" "${PROJECT_SOURCE_DIR}/config/ocr.providers.yaml"
    "${PROJECT_SOURCE_DIR}/config/translation.yaml" "${PROJECT_SOURCE_DIR}/config/translation.providers.yaml")
set_property(TARGET ak_ocr_desktop APPEND PROPERTY LINK_DEPENDS "${config_defaults}")
add_custom_command(TARGET ak_ocr_desktop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${ORT_DIR}/lib/onnxruntime.dll" "$<TARGET_FILE_DIR:ak_ocr_desktop>"
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ak_ocr_desktop>/config"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${config_defaults} "$<TARGET_FILE_DIR:ak_ocr_desktop>/config"
    VERBATIM)
if(MSVC)
  target_compile_options(ak_ocr_desktop_ui PUBLIC /utf-8)
endif()

set(AK_OCR_LLAMA_RUNTIME_DIR "${PROJECT_SOURCE_DIR}/third_party/llama-server" CACHE PATH
    "Directory containing the Windows llama-server executable and its runtime DLLs")
if(EXISTS "${AK_OCR_LLAMA_RUNTIME_DIR}/llama-server.exe")
  file(GLOB llama_runtime CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${AK_OCR_LLAMA_RUNTIME_DIR}/*.dll" "${AK_OCR_LLAMA_RUNTIME_DIR}/LICENSE*")
  list(APPEND llama_runtime "${AK_OCR_LLAMA_RUNTIME_DIR}/llama-server.exe")
  set_property(TARGET ak_ocr_desktop APPEND PROPERTY LINK_DEPENDS "${llama_runtime}")
  add_custom_command(TARGET ak_ocr_desktop POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:ak_ocr_desktop>/llama-server"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${llama_runtime} "$<TARGET_FILE_DIR:ak_ocr_desktop>/llama-server"
    VERBATIM)
endif()

find_program(AK_OCR_WINDEPLOYQT NAMES windeployqt windeployqt6
    HINTS "${Qt6_DIR}/../../../bin" NO_DEFAULT_PATH)
if(AK_OCR_WINDEPLOYQT)
  add_custom_command(TARGET ak_ocr_desktop POST_BUILD
    COMMAND "${AK_OCR_WINDEPLOYQT}" --no-translations --no-opengl-sw --no-system-d3d-compiler
            "$<TARGET_FILE:ak_ocr_desktop>"
    VERBATIM)
  if(MINGW)
    get_filename_component(compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(qt_bin "${AK_OCR_WINDEPLOYQT}" DIRECTORY)
    set(deploy_script "${CMAKE_CURRENT_SOURCE_DIR}/deploy_mingw_runtime.cmake")
    set_property(TARGET ak_ocr_desktop APPEND PROPERTY LINK_DEPENDS "${deploy_script}")
    add_custom_command(TARGET ak_ocr_desktop POST_BUILD
      COMMAND "${CMAKE_COMMAND}"
        "-Ddesktop_exe=$<TARGET_FILE:ak_ocr_desktop>"
        "-Dcompiler_bin=${compiler_bin}" "-Dqt_bin=${qt_bin}" "-Dobjdump=${CMAKE_OBJDUMP}"
        -P "${deploy_script}"
      VERBATIM)
  endif()
endif()
