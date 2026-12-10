# Builds the Henge app (android/app) with the Android SDK tools only, no Gradle: the same steps and
# tools as Fold Display's android\build-apk.ps1 (its tools\ folder: a JDK, build-tools 36, android-36).
# libhenge.so comes from: make -f android/Makefile NDK=... PVG_VK=1 B=build/android-app PIC=1 app-lib
$ErrorActionPreference='Stop'
$here=$PSScriptRoot
$repo=Split-Path -Parent (Split-Path -Parent $here)
# HENGE_ANDROID_TOOLS: a folder with jdk\ and android-sdk\ (build-tools 36.0.0, platforms\android-36)
$tools=if($env:HENGE_ANDROID_TOOLS){$env:HENGE_ANDROID_TOOLS}else{Join-Path (Split-Path -Parent $repo) 'android-tools'}
$env:JAVA_HOME=Join-Path $tools 'jdk'
$env:Path="$env:JAVA_HOME\bin;$env:Path"
$bt=Join-Path $tools 'android-sdk\build-tools\36.0.0'
$jar=Join-Path $tools 'android-sdk\platforms\android-36\android.jar'
$ndkbin=Join-Path (Split-Path -Parent $repo) 'toolchain\android-ndk-r28c\toolchains\llvm\prebuilt\windows-x86_64\bin'
$lib=Join-Path $repo 'build\android-app\libhenge.so'
if(-not (Test-Path $lib)){ throw "no ${lib}: build it first (make ... app-lib)" }
$out=Join-Path $repo 'build\android-apk'
if(Test-Path $out){ Remove-Item -LiteralPath $out -Recurse -Force }
foreach($d in 'gen','classes','dex','lib\arm64-v8a'){ New-Item -ItemType Directory -Force -Path (Join-Path $out $d) | Out-Null }

& (Join-Path $ndkbin 'llvm-strip.exe') --strip-debug -o (Join-Path $out 'lib\arm64-v8a\libhenge.so') $lib
if($LASTEXITCODE){ throw 'strip failed' }

$compiled=Join-Path $out 'res.zip'
& "$bt\aapt2.exe" compile --dir (Join-Path $here 'res') -o $compiled
if($LASTEXITCODE){ throw 'aapt2 compile failed' }
$unsigned=Join-Path $out 'unsigned.apk'
& "$bt\aapt2.exe" link -o $unsigned -I $jar --manifest (Join-Path $here 'AndroidManifest.xml') --java (Join-Path $out 'gen') --min-sdk-version 33 --target-sdk-version 34 $compiled
if($LASTEXITCODE){ throw 'aapt2 link failed' }

$sources=@(Get-ChildItem (Join-Path $here 'src') -Recurse -Filter *.java | ForEach-Object FullName) + @(Get-ChildItem (Join-Path $out 'gen') -Recurse -Filter *.java | ForEach-Object FullName)
& javac -encoding UTF-8 --release 11 -Xlint:-options -classpath $jar -d (Join-Path $out 'classes') @sources
if($LASTEXITCODE){ throw 'javac failed' }
$classes=@(Get-ChildItem (Join-Path $out 'classes') -Recurse -Filter *.class | ForEach-Object FullName)
& "$bt\d8.bat" --release --min-api 33 --lib $jar --output (Join-Path $out 'dex') @classes
if($LASTEXITCODE){ throw 'd8 failed' }

Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip=[IO.Compression.ZipFile]::Open($unsigned,'Update')
[void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,(Join-Path $out 'dex\classes.dex'),'classes.dex',[IO.Compression.CompressionLevel]::NoCompression)
[void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,(Join-Path $out 'lib\arm64-v8a\libhenge.so'),'lib/arm64-v8a/libhenge.so',[IO.Compression.CompressionLevel]::Optimal)
$zip.Dispose()

$aligned=Join-Path $out 'aligned.apk'
& "$bt\zipalign.exe" -f -p 4 $unsigned $aligned
if($LASTEXITCODE){ throw 'zipalign failed' }

# Its own signing key, made once on this PC and kept out of the repository (build/ is not committed).
$keys=Join-Path (Split-Path -Parent $repo) 'keys'
New-Item -ItemType Directory -Force -Path $keys | Out-Null
$ks=Join-Path $keys 'henge.keystore'
$pwFile=Join-Path $keys 'keystore.pass'
if(-not (Test-Path $ks)){
  $pw=[Convert]::ToBase64String([Security.Cryptography.RandomNumberGenerator]::GetBytes(24))
  [IO.File]::WriteAllText($pwFile,$pw)
  & keytool -genkeypair -keystore $ks -storepass $pw -keypass $pw -alias henge -keyalg EC -groupname secp256r1 -sigalg SHA256withECDSA -validity 9000 -dname 'CN=Henge for Android' 2>&1 | Out-Null
  if($LASTEXITCODE){ throw 'keytool failed' }
}
$pw=[IO.File]::ReadAllText($pwFile)
$apk=Join-Path $out 'Henge.apk'
& "$bt\apksigner.bat" sign --ks $ks --ks-pass "pass:$pw" --key-pass "pass:$pw" --min-sdk-version 33 --out $apk $aligned
if($LASTEXITCODE){ throw 'apksigner failed' }
"built $apk ({0:N0} KB)" -f ((Get-Item $apk).Length/1KB)
