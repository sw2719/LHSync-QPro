# Quest headset part: LHSync-quest.zip, a Magisk module with id lhsync.
# LHSync QPro: LHSYNC_QUEST_STOCK=ON builds the same part without the front cameras (no front.c image, lhsyncd
# ignores "O front") for the Quest 3, 3S and 2 (headsets/quest_stock): LHSync-quest-stock.zip, named LHSync.
cmake_minimum_required(VERSION 3.20)
project(lhsync_device_quest C)
include("${CMAKE_CURRENT_SOURCE_DIR}/../../common/device.cmake")
option(LHSYNC_QUEST_STOCK "the part without the front cameras (Quest 3, 3S, 2)" OFF)

lhsync_device_daemon(SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/quest.c" LIBS log)
if(LHSYNC_QUEST_STOCK)
  target_compile_definitions(lhsyncd PRIVATE LHSYNC_NO_FRONT=1)
  set(PART_ZIP LHSync-quest-stock.zip)
  set(PART_NAME LHSync)
  set(PART_AUTHOR "CreoleVR (built by LHSync-QPro)")
else()
  set(PART_ZIP LHSync-quest.zip)
  set(PART_NAME LHSync-QPro)
  set(PART_AUTHOR sw2719)
endif()

# Frida 17.10.0: lhsight runs on this version.
set(FRIDA_VERSION "17.10.0")
set(FRIDA_URL "https://github.com/frida/frida/releases/download/${FRIDA_VERSION}/frida-inject-${FRIDA_VERSION}-android-arm64.xz")
set(FRIDA_SHA256 "b71f0d1a75e444605ae57cdf80f21256ed056082f559dcecdb72ab8838549fb8")
set(FRIDA_INJECT "${CMAKE_BINARY_DIR}/frida/frida-inject-${FRIDA_VERSION}")
add_custom_command(
  OUTPUT "${FRIDA_INJECT}"
  COMMAND "${Python3_EXECUTABLE}" "${LHSYNC_DEVICE_TOOL}" fetch --xz --url "${FRIDA_URL}" --sha256 "${FRIDA_SHA256}"
          --out "${FRIDA_INJECT}"
  DEPENDS "${LHSYNC_DEVICE_TOOL}"
  VERBATIM)

set(SCRIPT_C "${CMAKE_BINARY_DIR}/lhsight.inline.js")
add_custom_command(
  OUTPUT "${SCRIPT_C}"
  COMMAND "${Python3_EXECUTABLE}" "${LHSYNC_DEVICE_TOOL}" inline --js "${CMAKE_CURRENT_SOURCE_DIR}/lhsight.js"
          --c "${CMAKE_CURRENT_SOURCE_DIR}/lhsight.c" --headers "${LHSYNC_COMMON_DIR}" --out "${SCRIPT_C}"
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/lhsight.js" "${CMAKE_CURRENT_SOURCE_DIR}/lhsight.c"
          "${LHSYNC_COMMON_DIR}/blobs.h" "${LHSYNC_COMMON_DIR}/short_frame.h" "${LHSYNC_DEVICE_TOOL}"
  VERBATIM)
# LHSync QPro: front.c, the front cameras' search, as a flat code image in lhsight.js (front_image.py). The stock part
# has none: lhsight.js then searches no front camera.
if(LHSYNC_QUEST_STOCK)
  set(SCRIPT "${SCRIPT_C}")
else()
  set(SCRIPT "${CMAKE_BINARY_DIR}/lhsight.js")
  add_custom_command(
    OUTPUT "${SCRIPT}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/front_image.py" --cc "${CMAKE_C_COMPILER}"
            --src "${CMAKE_CURRENT_SOURCE_DIR}/front.c" --js "${SCRIPT_C}" --out "${SCRIPT}" --tmp "${CMAKE_BINARY_DIR}/front"
    DEPENDS "${SCRIPT_C}" "${CMAKE_CURRENT_SOURCE_DIR}/front.c" "${CMAKE_CURRENT_SOURCE_DIR}/front_image.py"
    VERBATIM)
endif()

# versionCode: major * 10000 + minor * 100 + patch.
string(REPLACE "." ";" _v "${LHSYNC_VERSION}")
list(GET _v 0 _major)
list(GET _v 1 _minor)
list(GET _v 2 _patch)
math(EXPR VERSION_CODE "${_major} * 10000 + ${_minor} * 100 + ${_patch}")
set(PROP "${CMAKE_BINARY_DIR}/module.prop")
add_custom_command(
  OUTPUT "${PROP}"
  COMMAND "${Python3_EXECUTABLE}" "${LHSYNC_DEVICE_TOOL}" subst --in "${CMAKE_CURRENT_SOURCE_DIR}/module/module.prop.in"
          --out "${PROP}" "VERSION=${LHSYNC_VERSION}" "CODE=${VERSION_CODE}" "NAME=${PART_NAME}" "AUTHOR=${PART_AUTHOR}"
  DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/module/module.prop.in" "${LHSYNC_DEVICE_TOOL}" "${LHSYNC_ROOT}/VERSION"
  VERBATIM)

set(M "${CMAKE_CURRENT_SOURCE_DIR}/module")
lhsync_device_package(
  OUTPUT ${PART_ZIP}
  ENTRIES
    "t,755,META-INF/com/google/android/update-binary=${M}/META-INF/com/google/android/update-binary"
    "t,644,META-INF/com/google/android/updater-script=${M}/META-INF/com/google/android/updater-script"
    "t,755,customize.sh=${M}/customize.sh"
    "t,755,service.sh=${M}/service.sh"
    "t,755,uninstall.sh=${M}/uninstall.sh"
    "t,644,module.prop=${PROP}"
    "t,644,lhsight.js=${SCRIPT}"
    "b,755,lhsyncd=$<TARGET_FILE:lhsyncd>"
    "b,755,frida-inject=${FRIDA_INJECT}"
    "t,644,FRIDA-LICENSE.txt=${CMAKE_CURRENT_SOURCE_DIR}/FRIDA-LICENSE.txt"
    "t,644,LICENSE=${LHSYNC_ROOT}/LICENSE"
  DEPENDS lhsyncd "${PROP}" "${SCRIPT}" "${FRIDA_INJECT}")
