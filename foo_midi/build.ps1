# Buduje foo_midi.dll (x64, Release) kompilatorem z Visual Studio 2026.
# foo_midi 3.2.3 nie ma pliku .sln w repozytorium, wiec SolutionDir podajemy sami.
$root = $PSScriptRoot
$msbuild = "$env:ProgramFiles\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\amd64\MSBuild.exe"
$rootSlash = ($root -replace '\\', '/') + '/'
# Biblioteki z SDK tez potrzebuja WTL, a ich projekty nie znaja jego polozenia.
$env:CL = "/I`"$root\3rdParty\WTL10_10320\Include`""
Set-Location "$root\foo_midi"
& $msbuild foo_midi.vcxproj -nologo -m:6 -v:minimal `
    -p:Configuration=Release -p:Platform=x64 -p:PlatformToolset=v145 `
    "-p:SolutionDir=$rootSlash" -p:PostBuildEventUseInBuild=false `
    "-flp:logfile=$root\build.log;verbosity=normal;encoding=utf-8" | Select-String -Pattern ' error |: error|\.dll$|\.exe$|\.lib$' | Select-Object -First 60
exit $LASTEXITCODE
