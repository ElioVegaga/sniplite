# NSIS is a build tool only. Its standard Unicode uninstaller is the payload.
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$build = Join-Path $root 'build'
$stage = Join-Path $build ('uninstaller-' + [guid]::NewGuid().ToString('N'))
$output = Join-Path $build 'uninstall.exe'
$compiler = $env:MAKENSIS
if (!$compiler) {
    $candidates = @(
        (Join-Path ${env:ProgramFiles(x86)} 'NSIS/makensis.exe'),
        (Join-Path $env:ProgramFiles 'NSIS/makensis.exe'),
        (Join-Path $env:LOCALAPPDATA 'Programs/NSIS/makensis.exe')
    )
    $compiler = $candidates | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) } | Select-Object -First 1
    if (!$compiler) {
        $command = Get-Command makensis.exe -ErrorAction SilentlyContinue
        if ($command) { $compiler = $command.Source }
    }
}
if (!$compiler -or !(Test-Path -LiteralPath $compiler -PathType Leaf)) {
    throw 'Install NSIS 3 (Unicode) or set MAKENSIS to makensis.exe.'
}
$utf8 = New-Object Text.UTF8Encoding($true)
$lang = [IO.File]::ReadAllText((Join-Path $root 'src/lang_text.h'))
function Strings($name) {
    $m = [regex]::Match($lang, "(?s)X\($name,\s*(.*?)\)")
    $items = [regex]::Matches($m.Groups[1].Value, '"([^"]*)"')
    if ($items.Count -ne 8) { throw "Expected eight $name translations." }
    foreach ($i in $items) { $i.Groups[1].Value.Replace('$','$$').Replace('\n','$\r$\n') }
}
$locales = @('SimpChinese','TradChinese','English','Japanese','Korean','French','German','Spanish')
$confirm = @(Strings 'UNINST_CONFIRM')
$failed = @(Strings 'UNINST_FAILED')
$title = @(Strings 'UNINST_TITLE')
$translations = @(
    foreach ($i in 2,0,1,3,4,5,6,7) {
        $locale = $locales[$i]
        'LoadLanguageFile "${NSISDIR}\Contrib\Language files\' + $locale + '.nlf"'
        'LangString un.Confirm ${LANG_' + $locale.ToUpperInvariant() + '} "' + $confirm[$i] + '"'
        'LangString un.Failed ${LANG_' + $locale.ToUpperInvariant() + '} "' + $failed[$i] + '"'
    }
)
$links = foreach ($item in $title) { '!insertmacro RemoveOwned "$SMPROGRAMS\sniplite\' + $item + '.lnk"' }
$ocr = [IO.File]::ReadAllText((Join-Path $root 'src/ocr_get.c'))
$parts = [regex]::Match($ocr, '(?s)static const Part kParts\[\]\s*=\s*\{(.+?)\r?\n\};')
$notes = [regex]::Match($ocr, '(?s)kNotes\[\]\s*=\s*\{(.+?)\};')
if (!$parts.Success -or !$notes.Success) { throw 'Cannot read the OCR file manifest.' }
$files = foreach ($table in $parts,$notes) {
    foreach ($item in [regex]::Matches($table.Groups[1].Value, 'L"([a-zA-Z0-9_.-]+)"')) {
        foreach ($suffix in '', '.part', '.previous') {
            '!insertmacro RemoveOwned "$INSTDIR\ocr\' + $item.Groups[1].Value + $suffix + '"'
        }
    }
}
[void][IO.Directory]::CreateDirectory($stage)
try {
    [IO.File]::WriteAllLines((Join-Path $stage 'languages.nsh'), $translations, $utf8)
    [IO.File]::WriteAllLines((Join-Path $stage 'links.nsh'), $links, $utf8)
    [IO.File]::WriteAllLines((Join-Path $stage 'ocr.nsh'), $files, $utf8)
    & $compiler /V2 "/DSTAGE=$stage" (Join-Path $root 'res/uninstall.nsi')
    if ($LASTEXITCODE -ne 0) { throw "NSIS failed with code $LASTEXITCODE." }
    $ready = Join-Path $stage 'uninstall.exe'
    if ([IO.File]::Exists($output)) { [IO.File]::Replace($ready, $output, (Join-Path $stage 'previous.exe')) }
    else { [IO.File]::Move($ready, $output) }
    Write-Output "Built $output"
} finally {
    $staged = Get-Item -LiteralPath $stage
    if ($staged.Parent.FullName -eq [IO.Path]::GetFullPath($build) -and $staged.Name -match '^uninstaller-[a-f0-9]{32}$') {
        Remove-Item -LiteralPath $staged.FullName -Recurse -Force
    }
}
