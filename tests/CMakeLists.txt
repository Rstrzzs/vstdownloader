add_executable(BitHopDspFixtures dsp_fixtures.cpp)
target_link_libraries(BitHopDspFixtures PRIVATE BitHopAnalysis)
add_test(NAME independent_dsp_fixtures COMMAND BitHopDspFixtures)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME midi_bridge_mocks COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_bridge.py" -v)
endif()

if(BITHOP_BUILD_PLUGIN)
  # Link the implementation already used by the VST3 (do not build a parallel audio engine).
  add_executable(BitHopPluginChecks plugin_checks.cpp)
  target_link_libraries(BitHopPluginChecks PRIVATE BitHop)
  target_compile_definitions(BitHopPluginChecks PRIVATE BITHOP_QA_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
  target_include_directories(BitHopPluginChecks PRIVATE
    "${PROJECT_SOURCE_DIR}/Source"
    "$<TARGET_PROPERTY:BitHop,INCLUDE_DIRECTORIES>")
  target_compile_definitions(BitHopPluginChecks PRIVATE "$<TARGET_PROPERTY:BitHop,COMPILE_DEFINITIONS>")
  if(MSVC)
    target_compile_options(BitHopPluginChecks PRIVATE /utf-8 /bigobj)
  endif()
  add_test(NAME processor_import_workflow COMMAND BitHopPluginChecks)
  set_tests_properties(processor_import_workflow PROPERTIES TIMEOUT 65)
endif()
