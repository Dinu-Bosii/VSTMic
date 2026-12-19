add_executable(buffer_test unit/buffer.cpp)
target_link_libraries(buffer_test PRIVATE vstmic_options vstmic_audio)
add_test(NAME audio.buffer COMMAND buffer_test)

add_executable(recovery_test reliability/recovery.cpp)
target_link_libraries(recovery_test PRIVATE vstmic_options vstmic_engine ole32)
add_test(NAME plugin.recovery COMMAND recovery_test)
set_tests_properties(plugin.recovery PROPERTIES TIMEOUT 20)

# Never touch a real audio endpoint during the default test run.
add_executable(cable_test manual/cable.cpp)
target_link_libraries(cable_test PRIVATE vstmic_options vstmic_platform avrt ole32 uuid)

add_executable(dsp_test integration/chain.cpp)
target_link_libraries(dsp_test PRIVATE vstmic_options vstmic_engine vstmic_platform windowsapp avrt ole32)
add_dependencies(dsp_test VSTMic.Plugin)
add_test(NAME engine.chain COMMAND dsp_test)

add_executable(pipeline_test unit/pipeline.cpp)
target_link_libraries(pipeline_test PRIVATE vstmic_options vstmic_audio)
add_test(NAME audio.pipeline COMMAND pipeline_test)
set_tests_properties(audio.pipeline PROPERTIES TIMEOUT 10)

add_test(NAME ui.settings COMMAND ui_test --test)
set_tests_properties(ui.settings PROPERTIES TIMEOUT 20)

add_executable(editor_test manual/editor.cpp)
target_link_libraries(editor_test PRIVATE vstmic_options vstmic_engine ole32 user32)
add_dependencies(editor_test VSTMic.Plugin)

add_executable(state_test manual/state.cpp)
target_link_libraries(state_test PRIVATE vstmic_options vstmic_plugin vstmic_platform vstmic_ipc avrt vst3_loader)

add_executable(supervisor_test reliability/supervisor.cpp)
target_link_libraries(supervisor_test PRIVATE vstmic_options vstmic_tray user32)
add_test(NAME tray.relaunch COMMAND supervisor_test)
set_tests_properties(tray.relaunch PROPERTIES TIMEOUT 20)

add_executable(status_test unit/status.cpp)
target_link_libraries(status_test PRIVATE vstmic_options vstmic_ipc vstmic_tray)
add_test(NAME audio.status COMMAND status_test)

add_executable(dsp_unit_test unit/dsp.cpp)
target_link_libraries(dsp_unit_test PRIVATE vstmic_options vstmic_dsp)
add_test(NAME audio.dsp COMMAND dsp_unit_test)

add_executable(config_test integration/config.cpp)
target_link_libraries(config_test PRIVATE vstmic_options vstmic_config windowsapp)
add_test(NAME config.settings COMMAND config_test)

add_executable(client_test integration/client.cpp)
target_link_libraries(client_test PRIVATE vstmic_options vstmic_ipc user32)
add_test(NAME ipc.client COMMAND client_test)
