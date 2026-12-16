cmake_minimum_required(VERSION 3.16)
if(POLICY CMP0207)
  cmake_policy(SET CMP0207 NEW)
endif()

get_filename_component(desktop_bin "${desktop_exe}" DIRECTORY)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM windows+pe)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL objdump)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND "${objdump}")

# windeployqt copies Qt itself and the plugins. Resolve their remaining DLLs
# from the same Qt SDK and MinGW toolchain used to build the executable.
file(GLOB plugins LIST_DIRECTORIES false
  "${desktop_bin}/platforms/*.dll"
  "${desktop_bin}/imageformats/*.dll"
  "${desktop_bin}/styles/*.dll"
  "${desktop_bin}/generic/*.dll"
  "${desktop_bin}/networkinformation/*.dll"
  "${desktop_bin}/tls/*.dll")
file(GET_RUNTIME_DEPENDENCIES
  EXECUTABLES "${desktop_exe}"
  MODULES ${plugins}
  DIRECTORIES "${qt_bin}" "${compiler_bin}"
  PRE_EXCLUDE_REGEXES "^(api|ext)-ms-win-"
  POST_EXCLUDE_REGEXES "[/\\\\]([Ss][Yy][Ss][Tt][Ee][Mm]32|[Ss][Yy][Ss][Ww][Oo][Ww]64)[/\\\\]"
  RESOLVED_DEPENDENCIES_VAR dependencies
  UNRESOLVED_DEPENDENCIES_VAR missing
  CONFLICTING_DEPENDENCIES_PREFIX conflicts)

if(missing)
  message(FATAL_ERROR "Desktop runtime DLLs are missing: ${missing}")
endif()
foreach(name IN LISTS conflicts_FILENAMES)
  # Keep the deployed copy when the SDK also references its original copy.
  if(NOT "${desktop_bin}/${name}" IN_LIST conflicts_${name})
    message(FATAL_ERROR "Conflicting desktop runtime DLLs for ${name}: ${conflicts_${name}}")
  endif()
endforeach()
foreach(dependency IN LISTS dependencies)
  get_filename_component(directory "${dependency}" DIRECTORY)
  if(NOT directory STREQUAL desktop_bin)
    file(COPY "${dependency}" DESTINATION "${desktop_bin}")
  endif()
endforeach()
