$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$bin = Join-Path $root 'build/windows/bin/Release'
$stage = Join-Path $root "build/package-$([guid]::NewGuid())"
New-Item -ItemType Directory -Path $stage | Out-Null
try {
    foreach ($name in 'VSTMic.exe', 'VSTMic.UI.exe', 'VSTMic.Engine.exe', 'VSTMic.Plugin.exe',
                      'Microsoft.WindowsAppRuntime.Bootstrap.dll') {
        Copy-Item -LiteralPath "$bin/$name" -Destination $stage
    }
    Copy-Item "$root/src/config/defaults.json" "$stage/VSTMic.json"
    Copy-Item "$root/LICENSE" "$stage/LICENSE.txt"
    Copy-Item "$root/build/windows/_deps/steinberg-src/LICENSE.txt" "$stage/VST3-LICENSE.txt"
    Copy-Item "$root/build/winui/license.txt" "$stage/WinAppSDK-LICENSE.txt"
    Copy-Item "$root/build/winui/NOTICE.txt" "$stage/WinAppSDK-NOTICE.txt"
    Compress-Archive -Path "$stage/*" -DestinationPath "$root/build/VSTMic-windows-x64.zip" -Force
} finally {
    Remove-Item -LiteralPath $stage -Recurse -Force
}
