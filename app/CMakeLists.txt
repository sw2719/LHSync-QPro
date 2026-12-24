# lhsync_pages: the page set (app/pages/*.cpp): models, strings, commands, the four tabs, the samples.
file(GLOB _lhsync_pages_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/pages/*.cpp")
list(SORT _lhsync_pages_sources)
add_library(lhsync_pages STATIC ${_lhsync_pages_sources})
# LHSync QPro: the About tab's licence texts, made into byte arrays (about_texts.inc) from the files themselves.
set(_lhsync_about_files "kAboutLicense=LICENSE" "kAboutPretendard=third_party/pretendard/LICENSE.txt"
  "kAboutOpenVr=third_party/openvr/LICENSE" "kAboutOpenHouse=third_party/openhouse/LICENSE"
  "kAboutFrida=headsets/quest/device/FRIDA-LICENSE.txt" "kAboutPlutoVg=third_party/plutovg/LICENSE"
  "kAboutFreeType=third_party/plutovg/source/FTL.TXT")
set(_lhsync_about_text "// Made by app/CMakeLists.txt from the licence files; not edited by hand.\n")
foreach(_entry IN LISTS _lhsync_about_files)
  string(REPLACE "=" ";" _pair "${_entry}")
  list(GET _pair 0 _name)
  list(GET _pair 1 _file)
  file(READ "${CMAKE_SOURCE_DIR}/${_file}" _hex HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _hex "${_hex}")
  string(APPEND _lhsync_about_text "[[maybe_unused]] const unsigned char ${_name}[] = {${_hex}0};\n")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${_file}")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/about_texts.inc" CONTENT "${_lhsync_about_text}")
target_include_directories(lhsync_pages PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(lhsync_pages PUBLIC lhsync_ui lhsync_util lhsync_manifests)

# lhsync_setup: the headset setup (app/setup/*.cpp): adb, root module, discovery query, ssh console, runner.
file(GLOB _lhsync_setup_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/setup/*.cpp")
if(NOT LHSYNC_LINUX)
  list(FILTER _lhsync_setup_sources EXCLUDE REGEX "_linux\\.cpp$")
endif()
list(SORT _lhsync_setup_sources)
add_library(lhsync_setup STATIC ${_lhsync_setup_sources})
target_link_libraries(lhsync_setup PUBLIC lhsync_pages lhsync_platform)

# lhsync_appcore: the portable parts of the app: app/*.cpp without the Windows-only files below, the window files and
# the Linux-only files (*_linux.cpp).
set(LHSYNC_REPOSITORY "sw2719/LHSync-QPro" CACHE STRING "GitHub repository <owner>/<name> of the releases")  # LHSync QPro
set(_lhsync_app_windows main.cpp window_win.cpp tray_win.cpp overlay.cpp overlay_win.cpp preview.cpp icon_file.cpp)
file(GLOB _lhsync_appcore_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(FILTER _lhsync_appcore_sources EXCLUDE REGEX "/window_(sdl|win)\\.cpp$")
list(FILTER _lhsync_appcore_sources EXCLUDE REGEX "_linux\\.cpp$")
foreach(_f IN LISTS _lhsync_app_windows)
  list(REMOVE_ITEM _lhsync_appcore_sources "${CMAKE_CURRENT_SOURCE_DIR}/${_f}")
endforeach()
list(SORT _lhsync_appcore_sources)
add_library(lhsync_appcore STATIC ${_lhsync_appcore_sources})
target_link_libraries(lhsync_appcore PUBLIC lhsync_setup lhsync_pages lhsync_platform)
target_compile_definitions(lhsync_appcore PUBLIC "LHSYNC_REPOSITORY=\"${LHSYNC_REPOSITORY}\"")

# lhsync_app: the app, executable LHSync (Windows) or lhsync (Linux).
if(NOT LHSYNC_BUILD_APP)
  return()
endif()
if(LHSYNC_LINUX)
  # SDL2 from the system; the app links no OpenVR library (app/overlay_linux.cpp opens vrclient.so).
  find_package(SDL2 REQUIRED)
  add_executable(lhsync_app
    "${CMAKE_CURRENT_SOURCE_DIR}/main_linux.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/window_sdl.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/overlay.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/overlay_linux.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/preview.cpp")
  if(TARGET SDL2::SDL2)
    target_link_libraries(lhsync_app PRIVATE lhsync_appcore SDL2::SDL2 ${CMAKE_DL_LIBS})
  else()
    target_include_directories(lhsync_app PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(lhsync_app PRIVATE lhsync_appcore ${SDL2_LIBRARIES} ${CMAKE_DL_LIBS})
  endif()
  set_target_properties(lhsync_app PROPERTIES OUTPUT_NAME "lhsync")
  # The libraries of the package (bin/lib) are found before the system's. DT_RPATH, not DT_RUNPATH: it also counts for
  # what a library opens itself, as sdl2-compat (libSDL2-2.0.so.0) does with libSDL3.so.0.
  set_target_properties(lhsync_app PROPERTIES INSTALL_RPATH "$ORIGIN/../lib" BUILD_WITH_INSTALL_RPATH ON)
  target_link_options(lhsync_app PRIVATE "-static-libstdc++" "-static-libgcc" "-Wl,--disable-new-dtags")
  return()
endif()
if(NOT WIN32)
  return()
endif()
set(_lhsync_app_sources)
foreach(_f IN LISTS _lhsync_app_windows)
  list(APPEND _lhsync_app_sources "${CMAKE_CURRENT_SOURCE_DIR}/${_f}")
endforeach()
add_executable(lhsync_app WIN32 ${_lhsync_app_sources})
target_link_libraries(lhsync_app PRIVATE lhsync_appcore
  "${CMAKE_SOURCE_DIR}/third_party/openvr/lib/win64/openvr_api.lib" delayimp d3d11 dxgi)
set_target_properties(lhsync_app PROPERTIES OUTPUT_NAME "LHSync")
lhsync_add_fonts(lhsync_app)  # LHSync QPro: Pretendard
# openvr_api.dll loads at the first OpenVR call: the app runs without it in every mode except --server.
target_link_options(lhsync_app PRIVATE "/ENTRY:mainCRTStartup" "/DELAYLOAD:openvr_api.dll")
add_custom_command(TARGET lhsync_app POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
          "${CMAKE_SOURCE_DIR}/third_party/openvr/bin/win64/openvr_api.dll" "$<TARGET_FILE_DIR:lhsync_app>")

if(COMMAND lhsync_add_version_info)
  set(_lhsync_icon "${CMAKE_CURRENT_SOURCE_DIR}/res/LHSync.ico")
  if(EXISTS "${_lhsync_icon}")
    lhsync_add_version_info(lhsync_app DESCRIPTION "LHSync" ICON "${_lhsync_icon}" APP_MANIFEST)
  else()
    lhsync_add_version_info(lhsync_app DESCRIPTION "LHSync" APP_MANIFEST)
  endif()
endif()
