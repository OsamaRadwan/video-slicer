[CmdletBinding()]
param(
    [switch]$Engine,
    [switch]$Test,
    [switch]$Package,
    [ValidateRange(1,16)][int]$Jobs=5,
    [string]$ToolsRoot=(Join-Path $env:TEMP 'VideoSlicerTools-2.12.0')
)
$ErrorActionPreference='Stop'
Push-Location -LiteralPath $PSScriptRoot
$oldPath=$env:Path

function Get-VerifiedArchive($Path,$Url,$Digest) {
    if (!(Test-Path -LiteralPath $Path)) {
        Write-Host "Downloading $Path"
        curl.exe -fsSL --retry 3 --proto '=https' --proto-redir '=https' --max-time 600 $Url -o $Path
        if ($LASTEXITCODE) { throw "Could not fetch $Path" }
    }
    if ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ne $Digest) { throw "Unexpected SHA-256 for $Path" }
}
function Expand-VerifiedArchive($File,$Destination) {
    & "$env:SystemRoot\System32\tar.exe" -xf $File -C $Destination
    if ($LASTEXITCODE) { throw "Extraction failed for $File" }
}
function Invoke-NativeBuild {
    param([string]$Program,[string[]]$Options)
    & $Program @Options
    if ($LASTEXITCODE) {throw "$Program failed with exit code $LASTEXITCODE"}
}
try {
    New-Item -ItemType Directory -Force .build,dist,third_party,$ToolsRoot | Out-Null
    $ToolsRoot=(Resolve-Path -LiteralPath $ToolsRoot).Path
    if (!(Test-Path -LiteralPath "$ToolsRoot/w64devkit/VERSION.txt") -or
        (Get-Content "$ToolsRoot/w64devkit/VERSION.txt" -Raw).Trim() -ne '2.12.0') {
        Get-VerifiedArchive .build/w64devkit.7z.exe 'https://github.com/skeeto/w64devkit/releases/download/v2.12.0/w64devkit-x64-2.12.0.7z.exe' '1d4842404cc394b15e49978707e8995c8ba29da366bcd2c34561381ddd556d5e'
        Expand-VerifiedArchive .build/w64devkit.7z.exe $ToolsRoot
    }
    $rev='31e19f92f00c7003fa115047ce50978bc98c3a0d'
    if ($Engine -or $Package -or !(Test-Path dist/ffmpeg.exe)){
        Get-VerifiedArchive third_party/ffmpeg-8.1.4.tar.xz 'https://ffmpeg.org/releases/ffmpeg-8.1.4.tar.xz' '8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac'
        Get-VerifiedArchive "third_party/x264-$rev.tar.gz" "https://codeload.github.com/mirror/x264/tar.gz/$rev" 'd053c9d86988d6bc78237ca5205865c5ddf99c98ef4cd9927eec8f6d388f6dd9'
    }
    if ($Engine -or !(Test-Path dist/ffmpeg.exe)) {
        if ($ToolsRoot.Contains(' ')) {throw 'Use -ToolsRoot with a writable path without spaces to compile FFmpeg.'}
        $bash="$env:ProgramFiles\Git\bin\bash.exe"
        if(!(Test-Path $bash)){
            $git=(Get-Command git.exe).Source
            $bash=Join-Path (Split-Path (Split-Path $git)) 'bin\bash.exe'
        }
        if(!(Test-Path $bash)){throw 'Git for Windows is needed to compile the media engine.'}
        Get-VerifiedArchive .build/nasm.zip 'https://www.nasm.us/pub/nasm/releasebuilds/2.16.03/win64/nasm-2.16.03-win64.zip' '3ee4782247bcb874378d02f7eab4e294a84d3d15f3f6ee2de2f47a46aa7226e6'
        if(!(Test-Path "$ToolsRoot/nasm-2.16.03/nasm.exe")){Expand-VerifiedArchive .build/nasm.zip $ToolsRoot}
        if(!(Test-Path "$ToolsRoot/x264-$rev/configure")){Expand-VerifiedArchive "third_party/x264-$rev.tar.gz" $ToolsRoot}
        $recipe=(Get-FileHash engine.sh).Hash
        $ffRoot="$ToolsRoot/ffmpeg-8.1.4"
        if(!(Test-Path "$ToolsRoot/slicer-recipe.txt") -or (Get-Content "$ToolsRoot/slicer-recipe.txt" -Raw).Trim() -ne $recipe){
            if(Test-Path "$ffRoot/ffbuild/config.mak"){
                # Reconfigure on source or flag changes. Keep existing toolchains intact.
                $ffRoot="$ToolsRoot/ffmpeg-8.1.4-$($recipe.Substring(0,10))"
            }
            if(!(Test-Path "$ffRoot/configure")){
                New-Item -ItemType Directory -Force $ffRoot | Out-Null
                & "$env:SystemRoot\System32\tar.exe" -xf third_party/ffmpeg-8.1.4.tar.xz -C $ffRoot --strip-components 1
                if($LASTEXITCODE){throw 'Could not unpack FFmpeg.'}
            }
        }elseif(Test-Path "$ToolsRoot/slicer-folder.txt"){
            $ffRoot=Join-Path $ToolsRoot (Get-Content "$ToolsRoot/slicer-folder.txt" -Raw).Trim()
        }
        $folder=Split-Path $ffRoot -Leaf
        if($folder -notmatch '^ffmpeg-8\.1\.4(-[A-F0-9]{10})?$'){throw 'Unexpected FFmpeg folder.'}
        (Get-Content engine.sh -Raw).Replace('ffmpeg-8.1.4',$folder).Replace([string][char]13,'') | Set-Content "$ToolsRoot/engine.sh" -NoNewline -Encoding utf8NoBOM
        Copy-Item src/slicer_*.h $ToolsRoot
        Push-Location -LiteralPath $ToolsRoot
        try {
            & $bash ./engine.sh $Jobs
            if($LASTEXITCODE){throw 'Media engine build failed.'}
        } finally { Pop-Location }
        $folder | Set-Content "$ToolsRoot/slicer-folder.txt"
        $recipe | Set-Content "$ToolsRoot/slicer-recipe.txt"
        Copy-Item "$ffRoot/ffmpeg.exe" dist/ffmpeg.exe -Force
    }
    $env:Path="$ToolsRoot\w64devkit\bin;$oldPath"
    $cc=@('-std=c++20','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00','-DNOMINMAX','-Os','-s','-static',
        '-Wall','-Wextra','-Wno-missing-field-initializers','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-Wl,--no-insert-timestamp','-Isrc')
    $libs=@('-lgdiplus','-lgdi32','-lwinmm','-ldwmapi','-lcomctl32','-lole32','-lshell32','-luuid')
    $sources=@('src/ui.cpp','src/dialogs.cpp','src/actions.cpp')
    Invoke-NativeBuild g++.exe ($cc+@('src/icon.cpp','-o','.build/icon.exe','-lgdiplus','-lole32'))
    Invoke-NativeBuild .build/icon.exe
    Invoke-NativeBuild windres.exe @('-i','src/app.rc','-o','.build/resources.o')
    Invoke-NativeBuild g++.exe ($cc+@('-mwindows','-municode','src/main.cpp')+$sources+@('.build/resources.o','-o','dist/VideoSlicer.exe')+$libs)
    Copy-Item third_party/COPYING.GPLv2.txt,ThirdPartyNotices.txt,GUIDE.txt dist -Force
    if ($Test) {
        Copy-Item dist/ffmpeg.exe .build/ffmpeg.exe -Force
        Invoke-NativeBuild python.exe @('-u','tests/media.py')
        Invoke-NativeBuild python.exe @('-u','tests/join.py')
        Invoke-NativeBuild python.exe @('-u','-B','tests/multi.py')
        Invoke-NativeBuild g++.exe ($cc+@('tests/ui.cpp')+$sources+@('-o','.build/ui.exe','-lpsapi')+$libs)
        Invoke-NativeBuild .build/ui.exe
    }
    if ($Package) {
        $zip='VideoSlicer-1.2.0-win-x64.zip'
        $source='VideoSlicer-1.2.0-source.zip'
        Compress-Archive -Path dist/VideoSlicer.exe,dist/ffmpeg.exe,dist/GUIDE.txt,dist/ThirdPartyNotices.txt,dist/COPYING.GPLv2.txt -DestinationPath $zip -Force
        Compress-Archive -Path src,tests,third_party,build.ps1,engine.sh,GUIDE.txt,README.md,ThirdPartyNotices.txt,docs,.gitattributes,.gitignore -DestinationPath $source -Force
        Get-FileHash $zip,$source | ForEach-Object {$_.Hash.ToLowerInvariant()+'  '+(Split-Path $_.Path -Leaf)} | Set-Content SHA256SUMS.txt -Encoding ascii
    }
    Get-Item dist/*.exe | Format-Table Name,Length
} finally {
    $env:Path=$oldPath
    Pop-Location
}
