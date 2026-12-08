[CmdletBinding()]
param([string]$OutputDirectory, [string]$ReleaseDirectory, [string]$BundledModel, [switch]$MouseDiagnostics, [switch]$Release,
    [ValidateSet("legacy", "native", "compare")][string]$EquipmentBackend)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$projectRoot = Split-Path $PSScriptRoot -Parent
$builtAt = Get-Date
$dateLabel = $builtAt.ToString('yyyy-MM-dd-HHmmss')
if (!$OutputDirectory) {
    $OutputDirectory = Join-Path $projectRoot '../../exports'
    if (!$Release) { $OutputDirectory = Join-Path $OutputDirectory ($builtAt.ToString('yyyy-MM-dd-HHmmss')) }
}
if (!$ReleaseDirectory) { $ReleaseDirectory = Join-Path $projectRoot 'build/windows/x64/release' }
$output = [IO.Directory]::CreateDirectory($ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)).FullName
$binaryRoot = (Resolve-Path -LiteralPath $ReleaseDirectory).Path
$manifest = Join-Path $projectRoot 'manifest.json'
$version = (Get-Content -LiteralPath $manifest -Raw -Encoding utf8 | ConvertFrom-Json).version
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw "Invalid release version: $version" }
$lipVersion = [regex]::Match([IO.File]::ReadAllText("$projectRoot/lip.toml"), '(?m)^version\s*=\s*"([^"]+)"').Groups[1].Value
$buildVersion = [regex]::Match([IO.File]::ReadAllText("$projectRoot/xmake.lua"), '(?m)^set_version\("([^"]+)"\)').Groups[1].Value
if ($version -cne $lipVersion -or $version -cne $buildVersion) { throw "Version mismatch: manifest $version, lip $lipVersion, xmake $buildVersion" }
$label = if ($Release) { $version } else { $dateLabel }
$name = "YsmBedrock-$label"
$marker = Join-Path $binaryRoot 'ysm-equipment-backend.txt'
if (Test-Path -LiteralPath $marker -PathType Leaf) {
    $builtBackend = ([IO.File]::ReadAllText($marker)).Trim()
    if ($builtBackend -notin @('legacy','native','compare') -or ($EquipmentBackend -and $EquipmentBackend -ne $builtBackend)) {
        throw "Equipment backend does not match the build marker: $builtBackend"
    }
    $EquipmentBackend = $builtBackend
}
$nativeEquipment = $EquipmentBackend -in @('native','compare')
if ($nativeEquipment) { $name += '-LL26.60.13' }
if ($EquipmentBackend -eq 'compare') { $name += '-compare' }
$loaderSupport = if ($nativeEquipment) {
    'Requires LeviLamina Client 26.60.13 and the matching runtime data.'
} else {
    'The installer accepts LeviLamina Client 26.60.7 through 26.60.13.'
}
$bedrockBootArchive = "$name-BedrockBoot.zip"
$archives = @("$name.mcmod", "$name-source.zip", "$name-preview.zip", $bedrockBootArchive)
foreach ($file in $archives) {
    if (Test-Path -LiteralPath (Join-Path $output $file)) { throw "Output already exists: $file" }
}
foreach ($file in @('YsmBedrock.dll', 'YsmLegacyV3.dll', 'ysm-inspect.exe')) {
    if (!(Test-Path -LiteralPath (Join-Path $binaryRoot $file) -PathType Leaf)) { throw "Missing build output: $file" }
}
$official = Get-Content -LiteralPath "$projectRoot/licenses/wine-fox-source.json" -Raw -Encoding utf8 | ConvertFrom-Json
if ($official.filename -cnotmatch '^ysm-wine-fox\.(zip|ysm)$' -or $official.sha256 -notmatch '^[a-f0-9]{64}$') {
    throw 'Invalid official Wine Fox release record'
}
if (!$BundledModel) {
    $BundledModel = Join-Path "$projectRoot/assets" $official.filename
    if (!(Test-Path -LiteralPath $BundledModel) -and (Split-Path $projectRoot -Leaf) -eq 'source') {
        $BundledModel = Join-Path "$projectRoot/../mods/YsmBedrock/models" $official.filename
    }
}

$magical = Get-Content -LiteralPath "$projectRoot/licenses/magical-wine-fox-source.json" -Raw -Encoding utf8 | ConvertFrom-Json
if ($magical.filename -cne 'ysm-magical-wine-fox.zip') { throw 'Invalid Magical Wine Fox release record' }
$magicalPath = Join-Path "$projectRoot/assets" $magical.filename
if (!(Test-Path -LiteralPath $magicalPath) -and (Split-Path $projectRoot -Leaf) -eq 'source') {
    $magicalPath = Join-Path "$projectRoot/../mods/YsmBedrock/models" $magical.filename
}
$models = @($official, $magical)
$stage = Join-Path $output ('.ysm-package-' + [Guid]::NewGuid().ToString('N'))
$bundle = Join-Path $stage "$name-preview"
$mod = Join-Path $bundle 'mods/YsmBedrock'
$source = Join-Path $bundle 'source'
$published = @()
function New-ReleaseArchive([string]$root,[string]$path,[string]$prefix,[switch]$SourceArchive) {
    $zip = [IO.Compression.ZipFile]::Open($path,[IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($file in Get-ChildItem -LiteralPath $root -File -Recurse -Force) {
            $entry = $prefix + $file.FullName.Substring($root.Length+1).Replace('\','/')
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,$file.FullName,$entry,[IO.Compression.CompressionLevel]::Optimal)
        }
        if ($SourceArchive) {
            foreach ($model in $models) {
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,(Join-Path "$mod/models" $model.filename),
                ("assets/"+$model.filename),[IO.Compression.CompressionLevel]::Optimal)
            }
        }
    } finally { $zip.Dispose() }
}
try {
    foreach ($dir in @("$mod/models", $source, "$source/tests/fixtures", "$source/tools/legacy_v3_bridge")) {
        [void][IO.Directory]::CreateDirectory($dir)
    }
    Copy-Item -LiteralPath (Join-Path $binaryRoot 'YsmBedrock.dll'), (Join-Path $binaryRoot 'YsmLegacyV3.dll'), $manifest -Destination $mod
    if (!$Release -or $nativeEquipment) {
        $info = Get-Content -LiteralPath $manifest -Raw -Encoding utf8 | ConvertFrom-Json
        if (!$Release) { $info.description += " [Dev $dateLabel]" }
        if ($nativeEquipment) {
            $info.description += " [LeviLamina Client 26.60.13]"
            $info | Add-Member -Force -NotePropertyName extraInfo -NotePropertyValue ([ordered]@{
                testedLoader='LeviLamina Client 26.60.13'; testedRuntime='26.60.5-client.21'; equipmentBackend=$EquipmentBackend
            })
        }
        [IO.File]::WriteAllText("$mod/manifest.json", ($info | ConvertTo-Json -Depth 8))
    }
    foreach ($dir in @('resource_packs', 'licenses')) {
        Copy-Item -LiteralPath (Join-Path $projectRoot $dir) -Destination $mod -Recurse
    }
    foreach ($root in @($mod, $source)) {
        $ui = [IO.Directory]::CreateDirectory((Join-Path $root 'assets/ui')).FullName
        foreach ($file in @('icon.png', 'roulette.png', 'pointer.png', 'default_avatar.png', 'default_pack_icon.png')) {
            Copy-Item -LiteralPath (Join-Path $projectRoot "assets/ui/$file") -Destination $ui
        }
    }
    Copy-Item -LiteralPath (Join-Path $projectRoot 'THIRD_PARTY_NOTICES.md') -Destination $mod
    Copy-Item -LiteralPath $BundledModel -Destination (Join-Path "$mod/models" $official.filename)
    Copy-Item -LiteralPath $magicalPath -Destination (Join-Path "$mod/models" $magical.filename)
    foreach ($model in $models) {
        if ((Get-FileHash -LiteralPath (Join-Path "$mod/models" $model.filename)).Hash -ne $model.sha256) {
            throw "Bundled model SHA-256 mismatch: $($model.filename)"
        }
    }
    [IO.File]::WriteAllBytes((Join-Path $mod 'target-render-probe.enable'), [byte[]]@())
    if ($MouseDiagnostics) {
        [IO.File]::WriteAllBytes((Join-Path $mod 'mouse-diagnostics.enable'), [byte[]]@())
    }

    foreach ($item in @('src','docs','packages','licenses','resource_packs','xmake.lua','lip.toml','manifest.json','README.md','THIRD_PARTY_NOTICES.md','.gitignore')) {
        Copy-Item -LiteralPath (Join-Path $projectRoot $item) -Destination $source -Recurse -Force
    }
    foreach ($dir in @('tests','tools')) {
        Get-ChildItem -LiteralPath (Join-Path $projectRoot $dir) -File | Where-Object Extension -in '.cpp','.h','.ps1','.py' |
            Copy-Item -Destination (Join-Path $source $dir)
    }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'legacy_v3_bridge/bridge.cpp'), (Join-Path $PSScriptRoot 'legacy_v3_bridge/CMakeLists.txt') -Destination "$source/tools/legacy_v3_bridge"
    $fixtures = @('MeshCoordinateLab.zip','SignedCubeLab.zip','SignedCubeLabAllCutout.zip','SignedFaceLab.zip',
        'SignedFaceLabAllCutout.zip','UvLabBoneMirror.zip','UvLabBox.zip','UvLabBoxMirror.zip','UvLabCubeMirror.zip',
        'UvLabMissingSize.zip','UvLabPlain.zip','WorldInputs.zip','java_particle_registry_1_20_1.json',
        'java_particle_registry_1_21_1.json','java_surface_animation.json','native_bone_basis_26_60_05.json','source_rotation_reference.json',
        'wine_fox_hand_stack_26_60_05.json')
    foreach ($file in $fixtures) { Copy-Item -LiteralPath "$projectRoot/tests/fixtures/$file" -Destination "$source/tests/fixtures" }
    foreach ($file in Get-ChildItem -LiteralPath $source -Recurse -File -Force) {
        if ($file.Name -in 'ysm.json','room-sync.json','bedrock-live.json','server-model-client.json' -or
            $file.FullName.Substring($source.Length+1) -match '(^|[\\/])(models|room-share|room-cache|\.git|__pycache__)([\\/]|$)') {
            throw "Unexpected runtime or private model content: $($file.Name)"
        }
        if ($file.Extension -in '.ysm','.mcmod','.exe','.dll','.pdb','.log','.pyc','.zip') {
            if ($file.DirectoryName -ne (Join-Path $source 'tests\fixtures') -or $file.Name -notin $fixtures) {
                throw "Unexpected file in release source: $($file.Name)"
            }
        }
    }
    Copy-Item -LiteralPath "$projectRoot/README.md","$PSScriptRoot/ysm_relay.py","$PSScriptRoot/install.ps1","$binaryRoot/ysm-inspect.exe","$binaryRoot/YsmLegacyV3.dll" -Destination $bundle
    @"
YsmBedrock $label (manifest $version)
LeviLauncher: Import $name.mcmod into the appropriate instance.
BedrockBoot: Close the game, select LeviLamina under mod management, then import $bedrockBootArchive.
Engineering bundle: Extract it, close the game, and run .\install.ps1 -Instance 'game instance directory'.
Requires Minecraft 1.26.60.05 on Windows. $loaderSupport
Alt+Y opens the model library and Z opens the emote wheel. See README.md for room sharing and verification.
Includes the official Wine Fox and Magical Wine Fox models. See mods/YsmBedrock/licenses for attribution, sources and licenses.
"@ | Set-Content -LiteralPath "$bundle/安装说明.txt" -Encoding utf8
    $checks = Join-Path $projectRoot "build/verification/release-$label"
    foreach ($file in @('protocol.txt','native-room-integration.txt','ui-test.txt','mouse-replay.txt','native-touch.txt','relay-render.txt','packaging.txt','official-model.json','regression.txt')) {
        if (Test-Path -LiteralPath (Join-Path $checks $file)) {
            [void][IO.Directory]::CreateDirectory("$bundle/verification")
            Copy-Item -LiteralPath (Join-Path $checks $file) -Destination "$bundle/verification"
        }
    }
    New-ReleaseArchive $mod (Join-Path $stage $archives[0]) ''
    New-ReleaseArchive $mod (Join-Path $stage $bedrockBootArchive) 'YsmBedrock/'
    New-ReleaseArchive $source (Join-Path $stage $archives[1]) '' -SourceArchive
    New-ReleaseArchive $bundle (Join-Path $stage $archives[2]) "$name-preview/"
    foreach ($file in $archives) {
        $dest = Join-Path $output $file
        [IO.File]::Move((Join-Path $stage $file), $dest)
        $published += $dest
    }
} catch {
    foreach ($file in $published) { Remove-Item -LiteralPath $file -Force }
    throw
} finally {
    if ((Test-Path -LiteralPath $stage) -and ([IO.Directory]::GetParent((Resolve-Path -LiteralPath $stage).Path).FullName -eq $output)) {
        Remove-Item -LiteralPath $stage -Recurse -Force
    }
}
$published | ForEach-Object { Get-FileHash -LiteralPath $_ -Algorithm SHA256 }
