set(cache "${PROJECT_SOURCE_DIR}/build")
function(nuget_metadata name version sha folder)
    set(zip "${cache}/${folder}.zip")
    set(url "https://api.nuget.org/v3-flatcontainer/${name}/${version}/${name}.${version}.nupkg")
    file(DOWNLOAD "${url}" "${zip}" EXPECTED_HASH "SHA256=${sha}" TLS_VERIFY ON)
    if(NOT EXISTS "${cache}/${folder}/.ready")
        file(ARCHIVE_EXTRACT INPUT "${zip}" DESTINATION "${cache}/${folder}")
        file(TOUCH "${cache}/${folder}/.ready")
    endif()
endfunction()
nuget_metadata(microsoft.windowsappsdk 1.7.260224002
    1f28e5cac92c59bbfcf2767240bcfa302cc38e069f6ea9cd579cd8c1f0ed6380 winui)
nuget_metadata(microsoft.web.webview2 1.0.2903.40
    ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74 web)

set(sdk "${cache}/winui")
set(projection "${CMAKE_CURRENT_BINARY_DIR}/generated")
find_program(cppwinrt cppwinrt.exe HINTS
    "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64" REQUIRED)
add_custom_command(OUTPUT "${projection}/winrt/Microsoft.UI.Xaml.h"
    COMMAND "${cppwinrt}" -input "${sdk}/lib/uap10.0" "${sdk}/lib/uap10.0.18362"
        "${cache}/web/lib/Microsoft.Web.WebView2.Core.winmd" -reference sdk -output "${projection}"
    DEPENDS "${cache}/web.zip" "${cache}/winui.zip" VERBATIM)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS Main.xaml Row.xaml)
file(READ Main.xaml layout)
# Keep individual wide string literals below MSVC's length limit.
string(REPLACE "<ScrollViewer " ")XAML\"\nLR\"XAML(<ScrollViewer " layout "${layout}")
file(READ Row.xaml rowLayout)
configure_file(layout.hpp.in layout.hpp @ONLY)
add_executable(VSTMic.UI WIN32 main.cpp "${projection}/winrt/Microsoft.UI.Xaml.h")
target_include_directories(VSTMic.UI PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${projection}" "${sdk}/include")
target_compile_options(VSTMic.UI PRIVATE /bigobj)
target_link_libraries(VSTMic.UI PRIVATE vstmic_options windowsapp ole32 uuid comdlg32 comctl32
    "${sdk}/lib/win10-x64/Microsoft.WindowsAppRuntime.Bootstrap.lib")
add_custom_command(TARGET VSTMic.UI POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${sdk}/runtimes/win-x64/native/Microsoft.WindowsAppRuntime.Bootstrap.dll"
    "$<TARGET_FILE_DIR:VSTMic.UI>" VERBATIM)
