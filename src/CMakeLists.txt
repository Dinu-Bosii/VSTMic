set(hosting "${VST3_ROOT}/public.sdk/source/vst/hosting")
add_library(vst3_loader STATIC
    "${VST3_ROOT}/public.sdk/source/common/memorystream.cpp"
    "${hosting}/module_win32.cpp"
    "${hosting}/plugprovider.cpp")
target_compile_features(vst3_loader PRIVATE cxx_std_17)
target_link_libraries(vst3_loader PUBLIC sdk_hosting ole32 shell32)
add_executable(VSTMic.Plugin plugin/main.cpp)
target_link_libraries(VSTMic.Plugin PRIVATE vstmic_options avrt vst3_loader)
add_executable(VSTMic.Engine engine/main.cpp)
target_link_libraries(VSTMic.Engine PRIVATE vstmic_options avrt ole32 uuid windowsapp)
add_dependencies(VSTMic.Engine VSTMic.Plugin)
add_custom_command(TARGET VSTMic.Engine POST_BUILD
    COMMAND ${CMAKE_COMMAND} "-Ddestination=$<TARGET_FILE_DIR:VSTMic.Engine>/VSTMic.json"
            -P "${PROJECT_SOURCE_DIR}/cmake/InstallDefaults.cmake"
    VERBATIM)

add_executable(VSTMic WIN32 tray/main.cpp)
target_link_libraries(VSTMic PRIVATE vstmic_options ole32 uuid shell32 user32 gdi32 windowsapp)
add_dependencies(VSTMic VSTMic.Engine)
add_subdirectory(ui)
add_dependencies(VSTMic VSTMic.UI)
