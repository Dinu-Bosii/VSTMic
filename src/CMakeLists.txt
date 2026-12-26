# Consumers only inherit include paths from explicitly linked modules.
foreach(module IN ITEMS audio dsp engine ipc plugin tray platform)
    add_library(vstmic_${module} INTERFACE)
    target_include_directories(vstmic_${module} INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/${module}/include")
    target_link_libraries(vstmic_${module} INTERFACE vstmic_options)
endforeach()

add_library(vstmic_model INTERFACE)
target_include_directories(vstmic_model INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/config/include")
target_link_libraries(vstmic_model INTERFACE vstmic_options)
add_library(vstmic_config STATIC config/settings.cpp)
target_link_libraries(vstmic_config PUBLIC vstmic_model PRIVATE windowsapp)

add_library(vstmic_devices INTERFACE)
target_include_directories(vstmic_devices INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/platform/include")
target_link_libraries(vstmic_devices INTERFACE vstmic_options ole32 uuid)
target_link_libraries(vstmic_platform INTERFACE vstmic_devices)
target_link_libraries(vstmic_dsp INTERFACE vstmic_model)
target_link_libraries(vstmic_ipc INTERFACE vstmic_model)
target_link_libraries(vstmic_engine INTERFACE vstmic_audio vstmic_dsp vstmic_config vstmic_ipc)
target_link_libraries(vstmic_plugin INTERFACE vstmic_ipc)
target_link_libraries(vstmic_tray INTERFACE vstmic_ipc)

set(hosting "${VST3_ROOT}/public.sdk/source/vst/hosting")
add_library(vst3_loader STATIC
    "${VST3_ROOT}/public.sdk/source/common/memorystream.cpp"
    "${hosting}/module_win32.cpp"
    "${hosting}/plugprovider.cpp")
target_compile_features(vst3_loader PRIVATE cxx_std_17)
target_link_libraries(vst3_loader PUBLIC sdk_hosting ole32 shell32)
add_executable(VSTMic.Plugin plugin/main.cpp)
target_link_libraries(VSTMic.Plugin PRIVATE vstmic_plugin vstmic_platform avrt vst3_loader)
add_executable(VSTMic.Engine engine/main.cpp)
target_link_libraries(VSTMic.Engine PRIVATE vstmic_engine vstmic_platform avrt ole32 uuid windowsapp)
add_dependencies(VSTMic.Engine VSTMic.Plugin)
add_custom_command(TARGET VSTMic.Engine POST_BUILD
    COMMAND ${CMAKE_COMMAND} "-Ddestination=$<TARGET_FILE_DIR:VSTMic.Engine>/VSTMic.json"
            -P "${PROJECT_SOURCE_DIR}/cmake/InstallDefaults.cmake"
    VERBATIM)

add_executable(VSTMic WIN32 tray/main.cpp)
target_link_libraries(VSTMic PRIVATE vstmic_tray vstmic_config vstmic_devices ole32 uuid shell32 user32 advapi32 gdi32 windowsapp)
add_dependencies(VSTMic VSTMic.Engine)
add_subdirectory(ui)
add_dependencies(VSTMic VSTMic.UI)

foreach(app IN ITEMS VSTMic VSTMic.UI VSTMic.Engine VSTMic.Plugin)
    target_sources(${app} PRIVATE "${PROJECT_SOURCE_DIR}/assets/VSTMic.rc")
    target_include_directories(${app} PRIVATE "${PROJECT_SOURCE_DIR}/assets" "${CMAKE_BINARY_DIR}/generated")
endforeach()
