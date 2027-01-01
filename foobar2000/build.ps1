# Buduje foo_nesvrc6.fb2k-component (foobar2000 2.x, 64 bity) kompilatorem z Visual Studio.
# Uzycie: build.ps1 <folder SDK foobara 2025-03-07> [-Develop]
# W paczce jest tez konwerter z build\release. Z -Develop go nie ma i foobar uruchamia ten z build\release.
param([Parameter(Mandatory)][string]$Sdk, [switch]$Develop)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot
$out = "$repo\build\foobar2000"
New-Item -ItemType Directory -Force $out | Out-Null
$converter = "$repo\build\release\NesVrc6Export.exe"
Set-Content "$out\converter.h" $(if ($Develop) { "#define CONVERTER R`"($converter)`"" }) -Encoding utf8

$flags = '/nologo /c /MP /O2 /MD /EHsc /std:c++20 /utf-8 /W0 /Zc:__cplusplus /DUNICODE /D_UNICODE /DNDEBUG /D_WINDLL'
$include = ($out, $Sdk, "$Sdk\foobar2000", "$Sdk\pfc" | ForEach-Object { '/I"{0}"' -f $_ }) -join ' '
# Te same nazwy plikow sa w SDK i w pfc, wiec kazdy folder ma osobne miejsce na .obj.
$groups = @{
    player = "$PSScriptRoot\foo_nesvrc6.cpp"
    client = "$Sdk\foobar2000\foobar2000_component_client\component_client.cpp"
    sdk    = (Get-ChildItem "$Sdk\foobar2000\SDK\*.cpp").FullName
    pfc    = (Get-ChildItem "$Sdk\pfc\*.cpp" | Where-Object Name -NotIn 'synchro_nix.cpp', 'nix-objects.cpp', 'selftest.cpp', 'pfc-fb2k-hooks.cpp').FullName
}
$steps = @()
$objects = @()
foreach ($name in $groups.Keys) {
    New-Item -ItemType Directory -Force "$out\$name" | Out-Null
    Set-Content "$out\$name.rsp" ($flags, $include, ('/Fo"{0}/"' -f ("$out\$name" -replace '\\', '/')) + ($groups[$name] | ForEach-Object { '"{0}"' -f $_ }))  -Encoding unicode
    $steps += 'cl @"{0}\{1}.rsp"' -f $out, $name
    $objects += '"{0}\{1}\*.obj"' -f $out, $name
}
Set-Content "$out\link.rsp" ('/nologo /DLL', ('/OUT:"{0}\foo_nesvrc6.dll"' -f $out), $objects, ('"{0}\foobar2000\shared\shared-x64.lib"' -f $Sdk),
    'user32.lib ole32.lib shell32.lib gdi32.lib advapi32.lib shlwapi.lib uuid.lib') -Encoding unicode
$steps += 'link @"{0}\link.rsp"' -f $out
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath
$env:Path += ";${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer" # vcvars64.bat szuka tu vswhere.exe
Set-Content "$out\make.cmd" ('@call "{0}\VC\Auxiliary\Build\vcvars64.bat" >nul' -f $vs), ('@' + ($steps -join ' && ')) -Encoding ascii
& "$out\make.cmd"
if ($LASTEXITCODE) { exit 1 }

Compress-Archive (@("$out\foo_nesvrc6.dll") + $(if (-not $Develop) { $converter })) "$out\foo_nesvrc6.zip" -Force
Move-Item "$out\foo_nesvrc6.zip" "$out\foo_nesvrc6.fb2k-component" -Force
"$out\foo_nesvrc6.fb2k-component"
