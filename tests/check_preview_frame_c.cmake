file(MAKE_DIRECTORY "${TEST_DIR}")
set(movie "${TEST_DIR}/actor.3mm")
set(backgrounds "${CONTENT_DIR}/bkgds.3cn")
set(templates "${CONTENT_DIR}/tmpls.3cn")
execute_process(COMMAND "${FIXTURE_EXE}" "${movie}" "${backgrounds}" "${MAIN_CHK}" "${templates}"
  --actor-audio RESULT_VARIABLE result TIMEOUT 30)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "Cannot create the saved actor fixture: ${result}")
endif()
execute_process(COMMAND "${FRAME_EXE}" "${MAIN_CHK}" "${backgrounds}" "${templates}" "${movie}"
  RESULT_VARIABLE result TIMEOUT 30)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "C89 Preview actor playback failed: ${result}")
endif()
