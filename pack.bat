@echo off
rem The three executables of a release, into build\dist. Run build.bat first.
rem
rem   sniplite_win_setup_amd64.exe                    the installer. Its name never changes: installed
rem                                                   copies ask for it by name when they update
rem   sniplite_<version>_portable_x64.exe             sniplite.exe by itself: nothing to install, it runs
rem                                                   from wherever it is put
rem   sniplite_<version>_portable_with_OCR_x64.exe    runs directly, or extracts to sniplite.exe and ocr/
rem
rem The module is zipped here, with the tar that comes with Windows, out of build\ocr: onnxruntime.dll,
rem the two models, the four files of the Visual C++ runtime that DLL needs and the licenses of its
rem parts, with res\ocr-notice.txt as NOTICE.txt.
rem
rem   build\sniplite_ocr.zip            the whole module: what Settings downloads
rem   build\sniplite_ocr_runtime.zip    the runtime files and the notice: what completes a module from
rem                                     before they came with it
rem
rem This project publishes both once, under a tag of their own, which src\ocr_get.c names with the
rem size of each: the zips made here must have those sizes, so the program and what is published
rem cannot drift apart. In both, msvcp140.dll is the last of the runtime files: src\ocr_get.c says why.
rem
rem A changed module is published under a new tag, with its hashes in src\ocr_get.c.
setlocal
cd /d "%~dp0"
if not exist build\portable\sniplite.exe (echo build\portable\sniplite.exe is missing: run build.bat first & exit /b 1)
if not exist build\sniplite_win_setup_amd64.exe (echo the installer is missing: run build.bat first & exit /b 1)
set V=
for /f "tokens=3" %%v in ('findstr /C:"#define SNIPLITE_VERSION" src\common.h') do set V=%%v
set V=%V:L"=%
set V=%V:"=%
if not defined V (echo SNIPLITE_VERSION is missing in src\common.h & exit /b 1)
set RUNTIME=ocr/vcruntime140.dll ocr/vcruntime140_1.dll ocr/msvcp140_1.dll ocr/msvcp140.dll
set MODULE=ocr/PP-OCRv6_det_tiny.onnx ocr/PP-OCRv6_rec_tiny.onnx ocr/onnxruntime.dll %RUNTIME%
set LICENSES=ocr/LICENSE-onnxruntime.txt ocr/LICENSE-PaddleOCR.txt ocr/ThirdPartyNotices-onnxruntime.txt
set TAR=%SystemRoot%\System32\tar.exe
set D=build\dist

for %%f in (%MODULE% %LICENSES%) do if not exist build\ocr\%%~nxf (
  echo build\ocr\%%~nxf is missing: the module's files belong in build\ocr
  exit /b 1
)
for %%f in (%LICENSES%) do for %%n in (build\ocr\%%~nxf) do if %%~zn EQU 0 (
  echo build\ocr\%%~nxf is empty
  exit /b 1
)
rem Compare the unpacked inputs to the same hashes the app will use for downloaded OCR.
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -Command ^
 "$ErrorActionPreference='Stop';" ^
 "$spec=[regex]::Matches((Get-Content 'src/ocr_get.c' -Raw), '\{L\x22([^\x22]+)\x22,\s*(\d+),\s*\{([^}]+)\}\}');" ^
 "if($spec.Count -ne 7){throw 'Expected seven OCR input hashes'};" ^
 "$sha=[Security.Cryptography.SHA256]::Create(); try { foreach($entry in $spec){" ^
 "  $file=Get-Item -LiteralPath ('build/ocr/'+$entry.Groups[1].Value);" ^
 "  $expected=$entry.Groups[3].Value -replace '0x|[\s,]','';" ^
 "  $stream=$file.OpenRead(); try { $hash=[BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-','') } finally { $stream.Dispose() };" ^
 "  if($file.Length -ne [long]$entry.Groups[2].Value -or $hash -ne $expected){throw ('OCR input differs from src/ocr_get.c: '+$file.Name)}" ^
 "} } finally { $sha.Dispose() }" || exit /b 1

rem through more, the notice's lines end with CR LF whatever the checkout made of them: its size counts
"%SystemRoot%\System32\more.com" < res\ocr-notice.txt > build\ocr\NOTICE.txt || exit /b 1
set STAGE_NAME=pack-%RANDOM%-%RANDOM%
set STAGE=build\%STAGE_NAME%
mkdir %STAGE% || exit /b 1
set INSTALLER=sniplite_win_setup_amd64.exe
set PORTABLE=sniplite_%V%_portable_x64.exe
set OCR_EXE=sniplite_%V%_portable_with_OCR_x64.exe
set PAYLOAD=portable.zip
set ZIP=sniplite_ocr.zip
set RUNTIME_ZIP=sniplite_ocr_runtime.zip
"%TAR%" -a -c -f %STAGE%\%ZIP% -C build %MODULE% ocr/NOTICE.txt %LICENSES% || goto :fail
"%TAR%" -a -c -f %STAGE%\%RUNTIME_ZIP% -C build %RUNTIME% ocr/NOTICE.txt || goto :fail
call :sized %STAGE%\%ZIP% MODULE_BYTES || goto :fail
call :sized %STAGE%\%RUNTIME_ZIP% RUNTIME_BYTES || goto :fail
copy /y build\%INSTALLER% %STAGE%\%INSTALLER% >nul || goto :fail
copy /y build\portable\sniplite.exe %STAGE%\%PORTABLE% >nul || goto :fail
"%TAR%" -a -c -f %STAGE%\%PAYLOAD% --options zip:compression-level=9 -C build\portable sniplite.exe -C "%CD%\build" %MODULE% ocr/NOTICE.txt %LICENSES% || goto :fail
copy /b /y build\portable\sniplite.exe+%STAGE%\%PAYLOAD% %STAGE%\%OCR_EXE% >nul || goto :fail
del /q %STAGE%\%PAYLOAD% || goto :fail

"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -Command ^
 "$publish=[scriptblock]::Create([IO.File]::ReadAllText('pack-publish.ps1')); & $publish -Stage $env:STAGE_NAME -Version $env:V" || exit /b 1
for %%f in (%D%\%INSTALLER% %D%\%PORTABLE% %D%\%OCR_EXE% build\%ZIP% build\%RUNTIME_ZIP%) do echo %%~nxf  %%~zf bytes
exit /b 0

:fail
for %%f in (%INSTALLER% %PORTABLE% %OCR_EXE% %PAYLOAD% %ZIP% %RUNTIME_ZIP%) do if exist %STAGE%\%%f del /q %STAGE%\%%f
rmdir %STAGE%
exit /b 1

rem %1 has the size src\ocr_get.c names as %2, or the module is not the published one
:sized
for /f "tokens=3" %%v in ('findstr /C:"#define %2" src\ocr_get.c') do set BYTES=%%v
set BYTES=%BYTES:u=%
for %%f in (%1) do if not "%%~zf"=="%BYTES%" (
  echo %1 is %%~zf bytes, src\ocr_get.c names %BYTES% as %2
  exit /b 1
)
exit /b 0
