add_executable(kerf_tests test_core.cpp)
target_link_libraries(kerf_tests PRIVATE kerf_core)
target_compile_definitions(kerf_tests PRIVATE KERF_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
if(MINGW)
  target_link_options(kerf_tests PRIVATE -static)
endif()
add_test(NAME core COMMAND kerf_tests)

# Compares KerfCAM with files that SheetCam wrote. They are not part of this repository.
# Each folder below KERFCAM_COMPAT_DIR holds a .job, the .scpost it was made with and the .tap.
set(KERFCAM_COMPAT_DIR "" CACHE PATH "Folder of SheetCam jobs to compare against")
if(KERFCAM_COMPAT_DIR)
  add_test(NAME sheetcam_output COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:kerfcam-cli> -DDIR=${KERFCAM_COMPAT_DIR} -DROOT=${PROJECT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/compare.cmake)
endif()
