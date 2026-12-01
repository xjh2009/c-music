param(
    [Parameter(Mandatory)] [string] $Sdk,
    [Parameter(Mandatory)] [string] $BuildDirectory,
    [string] $Output,
    [string] $Platform = "android-34",
    [string] $BuildTools = "34.0.0",
    [string] $KeyStore,
    [string] $KeyAlias
)

$ErrorActionPreference = "Stop"
function Invoke-Tool([string] $Executable, [string[]] $Arguments) {
    & $Executable @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Executable exited with $LASTEXITCODE"
    }
}

$Sdk = (Resolve-Path -LiteralPath $Sdk).Path
$BuildDirectory = (Resolve-Path -LiteralPath $BuildDirectory).Path
if (!$Output) {
    $Output = Join-Path $BuildDirectory "b-music-arm64-preview.apk"
}
$Output = [IO.Path]::GetFullPath($Output)
New-Item -ItemType Directory -Force (Split-Path -Parent $Output) | Out-Null
if ($KeyStore) {
    $KeyStore = (Resolve-Path -LiteralPath $KeyStore).Path
    if (!$KeyAlias -or !$env:BMS_ANDROID_KEYSTORE_PASSWORD) {
        throw "A custom keystore requires -KeyAlias and BMS_ANDROID_KEYSTORE_PASSWORD."
    }
}

$cachePath = Join-Path $BuildDirectory "CMakeCache.txt"
$sdlEntry = Get-Content -LiteralPath $cachePath |
    Where-Object { $_ -match '^SDL3_SOURCE_DIR:[^=]+=' } | Select-Object -First 1
if (!$sdlEntry) {
    throw "SDL3_SOURCE_DIR is missing from $cachePath"
}
$sdl = ($sdlEntry -split '=', 2)[1]
$native = @(
    (Join-Path $BuildDirectory "libmain.so"),
    (Join-Path $BuildDirectory "_deps/sdl3-build/libSDL3.so")
)
foreach ($library in $native) {
    if (!(Test-Path -LiteralPath $library -PathType Leaf)) {
        throw "Native library missing: $library"
    }
}

$tools = Join-Path $Sdk "build-tools/$BuildTools"
$androidJar = Join-Path $Sdk "platforms/$Platform/android.jar"
$manifest = Join-Path $PSScriptRoot "AndroidManifest.xml"
$staging = Join-Path $BuildDirectory ("package-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force "$staging/classes", "$staging/dex" | Out-Null
try {
    $sources = @(Get-ChildItem -LiteralPath "$sdl/android-project/app/src/main/java/org/libsdl/app" -Filter "*.java" |
        ForEach-Object FullName)
    $sources += @(Get-ChildItem -LiteralPath "$PSScriptRoot/src" -Recurse -Filter "*.java" | ForEach-Object FullName)
    Invoke-Tool javac (@("--release", "8", "-encoding", "UTF-8", "-classpath", $androidJar,
        "-d", "$staging/classes") + $sources)
    Invoke-Tool jar @("--create", "--file", "$staging/classes.jar", "-C", "$staging/classes", ".")
    Invoke-Tool "$tools/d8.bat" @("--min-api", "28", "--lib", $androidJar, "--output", "$staging/dex",
        "$staging/classes.jar")
    Invoke-Tool "$tools/aapt2.exe" @("compile", "--dir", "$PSScriptRoot/res", "-o", "$staging/resources.zip")
    Invoke-Tool "$tools/aapt2.exe" @("link", "-I", $androidJar, "--manifest", $manifest,
        "--min-sdk-version", "28", "--target-sdk-version", "34", "-o", "$staging/unsigned.apk",
        "$staging/resources.zip")

    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::Open("$staging/unsigned.apk", [IO.Compression.ZipArchiveMode]::Update)
    try {
        [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, "$staging/dex/classes.dex", "classes.dex") |
            Out-Null
        foreach ($library in $native) {
            $filename = Split-Path -Leaf $library
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $library, "lib/arm64-v8a/$filename") |
                Out-Null
        }
    } finally {
        $zip.Dispose()
    }

    Invoke-Tool "$tools/zipalign.exe" @("-f", "4", "$staging/unsigned.apk", "$staging/aligned.apk")
    if ($KeyStore) {
        $store = $KeyStore
        $alias = $KeyAlias
        $password = "env:BMS_ANDROID_KEYSTORE_PASSWORD"
    } else {
        $store = Join-Path $BuildDirectory "preview.keystore"
        $alias = "androiddebugkey"
        $password = "pass:android"
        if (!(Test-Path -LiteralPath $store)) {
            Invoke-Tool keytool @("-genkeypair", "-storetype", "PKCS12", "-keystore", $store, "-storepass", "android",
                "-keypass", "android", "-alias", $alias, "-keyalg", "RSA", "-keysize", "2048",
                "-validity", "10000", "-dname", "CN=B Music Android Preview")
        }
    }
    Invoke-Tool "$tools/apksigner.bat" @("sign", "--ks", $store, "--ks-key-alias", $alias,
        "--ks-pass", $password, "--out", "$staging/signed.apk", "$staging/aligned.apk")
    Invoke-Tool "$tools/apksigner.bat" @("verify", "--verbose", "$staging/signed.apk")
    Copy-Item -LiteralPath "$staging/signed.apk" -Destination $Output
    Get-Item -LiteralPath $Output
} finally {
    $stagingPath = (Resolve-Path -LiteralPath $staging).Path
    if ([IO.Path]::GetDirectoryName($stagingPath) -eq $BuildDirectory) {
        Remove-Item -LiteralPath $stagingPath -Recurse -Force
    }
}
