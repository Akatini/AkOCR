add_executable(ak_ocr_desktop WIN32 main.cpp capture_overlay.cpp capture_panel.cpp desktop_app.cpp image_windows.cpp)
set_target_properties(ak_ocr_desktop PROPERTIES AUTOMOC ON)
target_link_libraries(ak_ocr_desktop PRIVATE Qt6::Widgets user32)
if(MSVC)
  target_compile_options(ak_ocr_desktop PRIVATE /utf-8)
endif()

find_program(AK_OCR_WINDEPLOYQT NAMES windeployqt windeployqt6
    HINTS "${Qt6_DIR}/../../../bin" NO_DEFAULT_PATH)
if(AK_OCR_WINDEPLOYQT)
  add_custom_command(TARGET ak_ocr_desktop POST_BUILD
    COMMAND "${AK_OCR_WINDEPLOYQT}" --no-translations --no-opengl-sw --no-system-d3d-compiler
            "$<TARGET_FILE:ak_ocr_desktop>"
    VERBATIM)
endif()
