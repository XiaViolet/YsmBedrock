param([Parameter(Mandatory=$true)][string]$ArtifactDirectory, [string]$PackageName, [string]$ReleaseDirectory)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$repo=Split-Path $PSScriptRoot -Parent
if (!$ReleaseDirectory) { $ReleaseDirectory = Join-Path $repo 'build/windows/x64/release' }
$version=(Get-Content -LiteralPath "$repo/manifest.json" -Raw -Encoding utf8 | ConvertFrom-Json).version
$artifactRoot=(Resolve-Path -LiteralPath $ArtifactDirectory).Path
if (!$PackageName) {
    $packages=@(Get-ChildItem -LiteralPath $artifactRoot -Filter 'YsmBedrock-*.mcmod' -File)
    if ($packages.Count -ne 1) { throw 'Specify -PackageName when the folder does not contain exactly one YsmBedrock .mcmod' }
    $PackageName=$packages[0].BaseName
}
$base=Join-Path $artifactRoot $PackageName
function Check([bool]$ok,[string]$message){if(!$ok){throw $message}}
$dependency = [regex]::Match([IO.File]::ReadAllText("$repo/lip.toml"), '(?m)^"github\.com/LiteLDev/LeviLamina"\s*=\s*"([^"]+)"')
Check ($dependency.Success -and $dependency.Groups[1].Value -ceq '>=26.60.10') 'Unexpected LeviMC catalog minimum; expected 26.60.10 without an upper cap'
$loaderVersions = @([regex]::Matches([IO.File]::ReadAllText("$repo/xmake.lua"), 'add_requires\("levilamina (\d+\.\d+\.\d+)",') |
    ForEach-Object { [version]$_.Groups[1].Value } | Sort-Object -Unique)
Check ($loaderVersions.Count -ge 1 -and $loaderVersions[0] -ge [version]'26.60.10') 'Invalid build-time loader versions'
$loaderVersion = $loaderVersions[-1].ToString()
function Entries([string]$path){
    $archive=[IO.Compression.ZipFile]::OpenRead($path)
    try {foreach($entry in $archive.Entries){$entry.FullName}} finally {$archive.Dispose()}
}
$official=Get-Content -LiteralPath "$repo/licenses/wine-fox-source.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$modelName=$official.filename
Check ($modelName -ceq 'ysm-wine-fox.zip') 'Unexpected official model release record'
$magical=Get-Content -LiteralPath "$repo/licenses/magical-wine-fox-source.json" -Raw -Encoding UTF8 | ConvertFrom-Json
Check ($magical.filename -ceq 'ysm-magical-wine-fox.zip') 'Unexpected magical model filename'
function Check-Model([string]$path,[string]$entryName,[string]$expected){
    $outer=[IO.Compression.ZipFile]::OpenRead($path)
    try {
        $model=$outer.GetEntry($entryName)
        Check ($null -ne $model) "Missing official model: $entryName"
        $stream=$model.Open();$hash=[Security.Cryptography.SHA256]::Create()
        try {$digest=[BitConverter]::ToString($hash.ComputeHash($stream)).Replace('-','')} finally {$stream.Dispose();$hash.Dispose()}
        Check ($digest -eq $expected) "Official model changed: $entryName"
    } finally {$outer.Dispose()}
}
function Check-TaczManifest([string]$path, [string]$prefix, [string]$dllHash) {
    $archive = [IO.Compression.ZipFile]::OpenRead($path)
    try {
        $manifestEntry = $archive.GetEntry($prefix + 'manifest.json')
        Check ($null -ne $manifestEntry) "Missing TaCZ manifest in $path"
        $reader = [IO.StreamReader]::new($manifestEntry.Open())
        try { $info = $reader.ReadToEnd() | ConvertFrom-Json } finally { $reader.Dispose() }
        $dependencies = $info.optionalDependencies
        Check ($dependencies -is [array] -and $dependencies.Count -eq 1 -and
            $dependencies[0].name -ceq 'tacz') "Invalid optionalDependencies array in $path"
        Check (!($info.dependencies | Where-Object { $_.name -eq 'tacz' })) "TaCZ is a required dependency in $path"
        if ($dllHash) {
            $entry = $archive.GetEntry($prefix + 'YsmBedrock.dll')
            Check ($null -ne $entry) "Missing release DLL in $path"
            $stream = $entry.Open()
            $sha = [Security.Cryptography.SHA256]::Create()
            try { $digest = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '') }
            finally { $stream.Dispose(); $sha.Dispose() }
            Check ($digest -ceq $dllHash) "Packaged YsmBedrock.dll differs from the release build in $path"
        }
    } finally { $archive.Dispose() }
}
$releaseDll = Join-Path $ReleaseDirectory 'YsmBedrock.dll'
$dllHash = (Get-FileHash -LiteralPath $releaseDll).Hash
Check-TaczManifest "$base.mcmod" '' $dllHash
Check-TaczManifest "$base-BedrockBoot.zip" 'YsmBedrock/' $dllHash
Check-TaczManifest "$base-source.zip" '' ''
Check-TaczManifest "$base-preview.zip" "$PackageName-preview/mods/YsmBedrock/" $dllHash
Check-TaczManifest "$base-preview.zip" "$PackageName-preview/source/" ''
$mod=@(Entries "$base.mcmod")
Check ('YsmAttachableProbe.dll' -cnotin $mod) 'In-game SDK probe was bundled as a player dependency'
$bootArchive="$base-BedrockBoot.zip"
$bootEntries=@(Entries $bootArchive)
Check ($bootEntries.Count -eq $mod.Count) 'BedrockBoot payload size differs from mcmod entry count'
foreach($name in $mod){Check ("YsmBedrock/$name" -cin $bootEntries) "Missing BedrockBoot entry $name"}
$src=@(Entries "$base-source.zip")
$engineering=@(Entries "$base-preview.zip")
Check (!(($mod + $bootEntries + $src + $engineering) -match '(?i)(^|/)tacz\.(dll|lib)$|TACZ-Bedrock-sdk[^/]*\.zip$')) 'A TaCZ binary or SDK archive was bundled'
foreach($file in @('manifest.json','YsmBedrock.dll','YsmLegacyV3.dll','THIRD_PARTY_NOTICES.md','licenses/YSM-Apache-2.0.txt','resource_packs/ysm_particles/manifest.json','target-render-probe.enable')){
    Check ($file -cin $mod) "Missing install entry $file"
}
Check (@($mod -cmatch '^models/').Count -eq 2) 'Runtime must have exactly two bundled models'
Check (!(($mod -cne "models/$modelName" -cne "models/$($magical.filename)") -match '\.(ysm|zip)$|^source/|^build/|^logs/|^room-(share|cache)/')) 'Unexpected private or development content in mcmod'
$uiImages = @('assets/ui/icon.png', 'assets/ui/roulette.png', 'assets/ui/pointer.png', 'assets/ui/default_avatar.png', 'assets/ui/default_pack_icon.png')
foreach ($image in $uiImages) {
    Check ($image -cin $mod -and $image -cin $src) "Missing UI image $image"
}
Check (@($src -cmatch '^assets/' | Where-Object { $_ -cnotin $uiImages }).Count -eq 2) 'Source must have exactly two bundled models alongside the UI images'
Check (@($engineering -match '/(assets|models)/[^/]+\.(zip|ysm)$').Count -eq 2) 'Engineering bundle contains duplicate or unrelated models'
foreach ($sample in @($official,$magical)) {
    Check-Model "$base.mcmod" "models/$($sample.filename)" $sample.sha256
    Check-Model $bootArchive "YsmBedrock/models/$($sample.filename)" $sample.sha256
    Check-Model "$base-source.zip" "assets/$($sample.filename)" $sample.sha256
    Check-Model "$base-preview.zip" "$PackageName-preview/mods/YsmBedrock/models/$($sample.filename)" $sample.sha256
}
foreach($file in @('packages/tacz-sdk.lua','.gitignore','README.md','THIRD_PARTY_NOTICES.md','licenses/YSM-Apache-2.0.txt','xmake.lua','lip.toml','src/Mod.cpp','tools/install.ps1','tools/legacy_v3_bridge/CMakeLists.txt','tests/native_attachable_probe.cpp','tests/fixtures/SignedFaceLab.zip')){
    Check ($file -cin $src) "Missing source entry $file"
}
Check (!($src -match '(^|/)(\.git|build|vendor|logs|models|room-cache|room-share|__pycache__)/|\.(ysm|exe|dll|log|pdb|pyc)$|(^|/)(ysm|bedrock-live|room-sync)\.json$')) 'Source archive contains runtime or personal data'
Write-Output 'PASS all four archives carry both pinned official Wine Fox models; launcher layouts, DLLs, render flag, synthetic fixtures and licenses verified.'

$temp=Join-Path ([IO.Path]::GetTempPath()) ('ysm-install-regression-'+[Guid]::NewGuid().ToString('N'))
try {
    $bootMods=Join-Path $temp 'config/BedrockBoot2/levilamina/ll.mods'
    [IO.Compression.ZipFile]::ExtractToDirectory($bootArchive,$bootMods)
    $folders=@(Get-ChildItem -LiteralPath $bootMods -Directory)
    Check ($folders.Count -eq 1 -and $folders[0].Name -ceq 'YsmBedrock') 'Incorrect BedrockBoot mod folder'
    $info=Get-Content -Raw -Encoding utf8 -LiteralPath (Join-Path $folders[0].FullName 'manifest.json') | ConvertFrom-Json
    Check ($info.name -ceq 'YsmBedrock' -and $info.version -ceq $version -and $info.platform -ceq 'client') 'BedrockBoot discovery metadata mismatch'
    if ($PackageName -match '^YsmBedrock-(\d{4}-\d{2}-\d{2})$') {
        Check ($info.description.EndsWith("[Dev $($Matches[1])]")) 'Missing development date in the packaged manifest'
    }
    if ($PackageName -ceq "YsmBedrock-$version") {
        Check (!$info.description.Contains('[Dev ')) 'Release carries a development label'
    }
    Check (Test-Path -LiteralPath (Join-Path $folders[0].FullName $info.entry) -PathType Leaf) 'BedrockBoot entry DLL missing'
    Write-Output "PASS isolated BedrockBoot extraction and mod discovery: $($info.name) $($info.version), $($info.entry)."
    $instance=Join-Path $temp 'test instance'
    $modDir=Join-Path $instance 'mods/YsmBedrock'
    foreach($dir in @('.levilauncher','mods/LeviLamina')){[void][IO.Directory]::CreateDirectory((Join-Path $instance $dir))}
    [IO.File]::WriteAllBytes("$instance/Minecraft.Windows.exe",[byte[]]@())
    [IO.File]::WriteAllText("$instance/.levilauncher/instance.json",'{"gameVersion":"1.26.60.05"}')
    $loaderManifest = "$instance/mods/LeviLamina/manifest.json"
    [IO.File]::WriteAllText($loaderManifest,'{"version":"26.60.15"}')
    $rejected = $false
    try { & "$repo/tools/install.ps1" -Instance $instance -Package "$base-preview.zip" }
    catch { $rejected = $_.Exception.Message -like 'Requires Minecraft*' }
    Check ($rejected -and !(Test-Path -LiteralPath $modDir)) 'Manual installer accepted an unverified loader or changed the instance'
    $nativeEquipment = $info.extraInfo.equipmentBackend -in @('native','compare')
    if ($nativeEquipment) {
        Check ($loaderVersion -ceq '26.60.13') 'Update the native backend compatibility check for the new loader'
        foreach ($otherVersion in @('26.60.12', '26.60.14')) {
            [IO.File]::WriteAllText($loaderManifest,(@{version=$otherVersion} | ConvertTo-Json -Compress))
            $rejected = $false
            try { & "$repo/tools/install.ps1" -Instance $instance -Package "$base-preview.zip" }
            catch { $rejected = $_.Exception.Message -like '*native equipment build requires*' }
            Check ($rejected -and !(Test-Path -LiteralPath $modDir)) "Native equipment was installed on $otherVersion"
        }
    }
    $installVersion = if ($nativeEquipment) { $loaderVersion } else { '26.60.14' }
    [IO.File]::WriteAllText($loaderManifest,(@{version=$installVersion} | ConvertTo-Json -Compress))
    & "$repo/tools/install.ps1" -Instance $instance -Package "$base-preview.zip"
    foreach ($image in $uiImages) {
        Check ((Get-FileHash -LiteralPath "$modDir/$image").Hash -ceq (Get-FileHash -LiteralPath "$repo/$image").Hash) "Fresh install lost UI image $image"
    }
    Check (Test-Path -LiteralPath "$modDir/target-render-probe.enable" -PathType Leaf) 'Fresh install lost render flag'
    $mouseDiagnostics = 'mouse-diagnostics.enable' -cin $mod
    Check ((Test-Path -LiteralPath "$modDir/mouse-diagnostics.enable") -eq $mouseDiagnostics) 'Mouse diagnostics flag differs from package'
    if ($mouseDiagnostics) { [IO.File]::Delete("$modDir/mouse-diagnostics.enable") }
    Check (@(Get-ChildItem -LiteralPath "$modDir/models" -Force).Count -eq 2) 'Fresh install has unexpected bundled assets'
    Check ((Get-FileHash -LiteralPath "$modDir/models/$modelName").Hash -eq $official.sha256) 'Official sample failed fresh install'
    $sentinels=@("models/$modelName",'models/private.ysm','room-share/shared.zip','room-cache/private/kept','room-sync.json','custom-preferences.json')
    $value='installation sentinel '+[Guid]::NewGuid().ToString()
    foreach($file in $sentinels){
        $path=Join-Path $modDir $file
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($path))
        [IO.File]::WriteAllText($path,$value)
    }
    [IO.File]::WriteAllText("$modDir/target-render-probe.enable",$value)
    if (!$nativeEquipment) { [IO.File]::WriteAllText($loaderManifest,'{"version":"26.60.9"}') }
    & "$repo/tools/install.ps1" -Instance $instance -Package "$base-preview.zip"
    Check ([IO.File]::ReadAllText("$modDir/target-render-probe.enable") -ceq $value) 'Update overwrote existing render flag'
    [IO.File]::Delete("$modDir/target-render-probe.enable")
    $expanded=Join-Path $temp expanded
    [IO.Compression.ZipFile]::ExtractToDirectory("$base-preview.zip",$expanded)
    $bundle=Join-Path $expanded "$PackageName-preview"
    # Recreate the source-checkout layout using the same DLL and unannotated repository manifest.
    $direct = Join-Path $bundle 'source'
    $bin = [IO.Directory]::CreateDirectory((Join-Path $direct 'build/windows/x64/release')).FullName
    Copy-Item -LiteralPath "$modDir/YsmBedrock.dll","$modDir/YsmLegacyV3.dll" -Destination $bin
    Get-ChildItem -LiteralPath "$bundle/mods/YsmBedrock/models" -File | Copy-Item -Destination "$direct/assets"
    $directMod = Join-Path $temp 'direct instance'
    [void][IO.Directory]::CreateDirectory("$directMod/mods/LeviLamina")
    Copy-Item -LiteralPath "$instance/.levilauncher" -Destination $directMod -Recurse
    Copy-Item -LiteralPath "$instance/Minecraft.Windows.exe" -Destination $directMod
    [IO.File]::WriteAllText("$directMod/mods/LeviLamina/manifest.json",'{"version":"26.60.12"}')
    foreach ($backend in 'native','compare') {
        [IO.File]::WriteAllText("$bin/ysm-equipment-backend.txt",$backend)
        $rejected = $false
        try { & "$direct/tools/install.ps1" -Instance $directMod }
        catch { $rejected = $_.Exception.Message -like '*native equipment build requires*' }
        Check ($rejected -and !(Test-Path "$directMod/mods/YsmBedrock")) "Source installer accepted $backend on an older ABI"
    }
    [IO.File]::WriteAllText("$directMod/mods/LeviLamina/manifest.json",'{"version":"26.60.13"}')
    & "$direct/tools/install.ps1" -Instance $directMod
    $directManifest = Get-Content -Raw "$directMod/mods/YsmBedrock/manifest.json" | ConvertFrom-Json
    foreach ($image in $uiImages) {
        Check ((Get-FileHash -LiteralPath "$directMod/mods/YsmBedrock/$image").Hash -ceq (Get-FileHash -LiteralPath "$repo/$image").Hash) "Source install lost UI image $image"
    }
    Check ($directManifest.extraInfo.equipmentBackend -eq 'compare') 'Source install lost its backend identity'
    [IO.File]::WriteAllText("$bin/ysm-equipment-backend.txt",'legacy')
    [IO.File]::WriteAllText("$directMod/mods/LeviLamina/manifest.json",'{"version":"26.60.14"}')
    & "$direct/tools/install.ps1" -Instance $directMod
    Write-Output 'PASS source installer checks native, compare and legacy build markers.'
    if (!$nativeEquipment) { [IO.File]::WriteAllText($loaderManifest,'{"version":"26.60.11"}') }
    [IO.File]::WriteAllText("$modDir/YsmBedrock.dll",'old binary')
    if ($mouseDiagnostics) { [IO.File]::Delete("$modDir/mouse-diagnostics.enable") }
    & "$bundle/install.ps1" -Instance $instance
    Check ((Test-Path -LiteralPath "$modDir/mouse-diagnostics.enable") -eq $mouseDiagnostics) 'Extracted installer lost mouse diagnostics choice'
    Check (!(Test-Path -LiteralPath "$modDir/target-render-probe.enable")) 'Update re-enabled intentionally removed flag'
    Check ((Get-FileHash -LiteralPath "$modDir/YsmBedrock.dll").Hash -eq (Get-FileHash -LiteralPath "$bundle/mods/YsmBedrock/YsmBedrock.dll").Hash) 'DLL was not updated'
    foreach($file in $sentinels){Check ([IO.File]::ReadAllText((Join-Path $modDir $file)) -ceq $value) "Update overwrote $file"}
    $officialFiles=@(Get-ChildItem -LiteralPath "$modDir/models" -File | Where-Object {(Get-FileHash -LiteralPath $_.FullName).Hash -eq $official.sha256})
    Check ($officialFiles.Count -eq 1 -and $officialFiles[0].Name -cne $modelName) 'A conflicting personal filename hid or duplicated the official model'
    Check (!(Test-Path -LiteralPath "$modDir/resource_packs/resource_packs")) 'Nested resources after repeated updates'
    Write-Output 'PASS archive and extracted installers on an isolated Windows instance layout; repeated upgrades preserve private files, configuration, cache and render flag settings, and refresh the DLL.'
} finally {
    if ((Test-Path -LiteralPath $temp) -and ([IO.Directory]::GetParent((Resolve-Path -LiteralPath $temp).Path).FullName -eq [IO.Path]::GetTempPath().TrimEnd('\','/'))) {
        Remove-Item -LiteralPath $temp -Recurse -Force
    }
}
