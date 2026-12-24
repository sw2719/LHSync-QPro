# LHSync QPro: lhsync_add_fonts(<target>)
#
# Windows: adds a resource script to <target> with Pretendard Regular and SemiBold (third_party/pretendard, SIL Open
# Font License 1.1) as RCDATA resources 201 and 202 (ui/canvas_d2d.h: kFontRegular, kFontSemiBold). The page's
# DirectWrite canvas loads them for the process only; without them it draws with Segoe UI. Other systems: no change.
function(lhsync_add_fonts target)
  if(NOT WIN32)
    return()
  endif()
  set(_dir "${CMAKE_SOURCE_DIR}/third_party/pretendard")
  set(_rc "${CMAKE_CURRENT_BINARY_DIR}/${target}_fonts.rc")
  file(WRITE "${_rc}"
       "201 RCDATA \"${_dir}/Pretendard-Regular.otf\"\n202 RCDATA \"${_dir}/Pretendard-SemiBold.otf\"\n")
  target_sources(${target} PRIVATE "${_rc}")
  set_source_files_properties("${_rc}" PROPERTIES OBJECT_DEPENDS
                              "${_dir}/Pretendard-Regular.otf;${_dir}/Pretendard-SemiBold.otf")
endfunction()
