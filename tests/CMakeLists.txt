add_executable(buffer_test buffer.cpp)
target_link_libraries(buffer_test PRIVATE vstmic_options)
add_test(NAME audio.buffer COMMAND buffer_test)

add_executable(recovery_test recovery.cpp)
target_link_libraries(recovery_test PRIVATE vstmic_options ole32)
add_test(NAME plugin.recovery COMMAND recovery_test)
set_tests_properties(plugin.recovery PROPERTIES TIMEOUT 10)

# Never touch a real audio endpoint during the default test run.
add_executable(cable_test cable.cpp)
target_link_libraries(cable_test PRIVATE vstmic_options avrt ole32 uuid)

add_executable(dsp_test dsp.cpp)
target_link_libraries(dsp_test PRIVATE vstmic_options windowsapp avrt ole32)
add_dependencies(dsp_test VSTMic.Plugin)
add_test(NAME audio.dsp COMMAND dsp_test)

add_executable(pipeline_test pipeline.cpp)
target_link_libraries(pipeline_test PRIVATE vstmic_options)
add_test(NAME audio.pipeline COMMAND pipeline_test)
set_tests_properties(audio.pipeline PROPERTIES TIMEOUT 10)

add_test(NAME ui.settings COMMAND VSTMic.UI --test)
set_tests_properties(ui.settings PROPERTIES TIMEOUT 20)

add_executable(editor_test editor.cpp)
target_link_libraries(editor_test PRIVATE vstmic_options ole32 user32)
add_dependencies(editor_test VSTMic.Plugin)

add_executable(state_test state.cpp)
target_link_libraries(state_test PRIVATE vstmic_options avrt vst3_loader)

add_executable(supervisor_test supervisor.cpp)
target_link_libraries(supervisor_test PRIVATE vstmic_options user32)
add_test(NAME tray.relaunch COMMAND supervisor_test)
set_tests_properties(tray.relaunch PROPERTIES TIMEOUT 20)

add_executable(status_test status.cpp)
target_link_libraries(status_test PRIVATE vstmic_options)
add_test(NAME audio.status COMMAND status_test)
