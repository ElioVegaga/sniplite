param(
    [Parameter(Mandatory=$true)][string]$Stage,
    [Parameter(Mandatory=$true)][string]$Version
)

$ErrorActionPreference = 'Stop'
$root = if ($PSScriptRoot) { $PSScriptRoot } else { (Get-Location).ProviderPath }
$build = Join-Path $root 'build'
$dist = Join-Path $build 'dist'
$journal = Join-Path $build '.pack-publish.txn'

function Attributes([string]$Path) {
    try { return [IO.File]::GetAttributes($Path) }
    catch [IO.FileNotFoundException] { return $null }
    catch [IO.DirectoryNotFoundException] { return $null }
}

function RegularFile([string]$Path) {
    $a = Attributes $Path
    if ($null -eq $a) { return $false }
    if ($a -band ([IO.FileAttributes]::Directory -bor [IO.FileAttributes]::ReparsePoint)) {
        throw "Not a regular file: $Path"
    }
    return $true
}

function PlainDirectory([string]$Path) {
    $a = Attributes $Path
    if ($null -eq $a -or -not ($a -band [IO.FileAttributes]::Directory) -or ($a -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Not a regular directory: $Path"
    }
}

function Plan([string]$Name, [string]$Ver, [string]$Format) {
    if ($Name -notmatch '^pack-[0-9]+-[0-9]+$' -or $Ver -notmatch '^[0-9]+(\.[0-9]+){2}([.-][A-Za-z0-9]+)*$') {
        throw 'Invalid package stage or version.'
    }
    $stageDir = Join-Path $build $Name
    PlainDirectory $stageDir
    $previous = Join-Path $stageDir 'previous'
    if ($null -ne (Attributes $previous)) { PlainDirectory $previous }
    $ocr = if ($Format -ceq 'SNIPLITE_PACK_1') { "sniplite_${Ver}_portable_with_OCR_x64.zip" }
           else { "sniplite_${Ver}_portable_with_OCR_x64.exe" }
    $files = @('sniplite_win_setup_amd64.exe', "sniplite_${Ver}_portable_x64.exe",
        $ocr, 'sniplite_ocr.zip', 'sniplite_ocr_runtime.zip')
    foreach ($file in $files) {
        $parent = if ($file -eq 'sniplite_ocr.zip' -or $file -eq 'sniplite_ocr_runtime.zip') { $build } else { $dist }
        [pscustomobject]@{
            New = Join-Path $stageDir $file
            Old = Join-Path $previous $file
            Target = Join-Path $parent $file
        }
    }
}

function HashStream([IO.Stream]$File) {
    $sha = [Security.Cryptography.SHA256]::Create()
    try { [BitConverter]::ToString($sha.ComputeHash($File)).Replace('-', '') }
    finally { $sha.Dispose() }
}

function HashFile([string]$Path) {
    $file = [IO.File]::OpenRead($Path)
    try { HashStream $file }
    finally { $file.Dispose() }
}

function ReadJournal {
    $lines = [IO.File]::ReadAllLines($journal)
    # The first writer used a literal backslash and n between records.
    if ($lines.Length -eq 1 -and $lines[0].StartsWith('SNIPLITE_PACK_1\n')) {
        $lines = $lines[0] -split '\\n'
    }
    if (-not (($lines.Length -eq 8 -and $lines[0] -ceq 'SNIPLITE_PACK_1') -or
              ($lines.Length -eq 8 -and $lines[0] -ceq 'SNIPLITE_PACK_2'))) {
        throw 'Unknown package journal format.'
    }
    $entries = @(
        for ($i = 3; $i -lt $lines.Length; $i++) {
            if ($lines[$i] -notmatch '^(-|[0-9a-f]{64}) ([0-9a-f]{64})$') {
                throw 'Invalid package journal hashes.'
            }
            $old = if ($Matches[1] -eq '-') { '' } else { $Matches[1] }
            [pscustomobject]@{ OldHash = $old; NewHash = $Matches[2] }
        }
    )
    [pscustomobject]@{ Format = $lines[0]; Stage = $lines[1]; Version = $lines[2]; Entries = $entries }
}

function CleanStage([string]$Name, $Plan) {
    $stageDir = Join-Path $build $Name
    foreach ($entry in $Plan) {
        foreach ($path in @($entry.New, $entry.Old)) {
            if (RegularFile $path) { [IO.File]::Delete($path) }
        }
    }
    $record = Join-Path $stageDir 'transaction'
    if (RegularFile $record) { [IO.File]::Delete($record) }
    $previous = Join-Path $stageDir 'previous'
    if ($null -ne (Attributes $previous)) { [IO.Directory]::Delete($previous) }
    [IO.Directory]::Delete($stageDir)
}

function Restore($State) {
    $plan = @(Plan $State.Stage $State.Version $State.Format)
    if ($State.Entries.Count -ne $plan.Count) { throw 'Incomplete package journal.' }
    $moves = [Collections.Generic.List[object]]::new()
    for ($i = $plan.Count - 1; $i -ge 0; $i--) {
        $item = $plan[$i]
        $saved = $State.Entries[$i]
        $target = RegularFile $item.Target
        $backup = RegularFile $item.Old
        if ($backup -or $saved.OldHash -eq '') {
            if ($backup -and (HashFile $item.Old) -ne $saved.OldHash) { throw "Unexpected backup: $($item.Old)" }
            if ($target) {
                if ((RegularFile $item.New) -or (HashFile $item.Target) -ne $saved.NewHash) {
                    throw "Unexpected package destination: $($item.Target)"
                }
                $moves.Add(@($item.Target, $item.New))
            }
            if ($backup) { $moves.Add(@($item.Old, $item.Target)) }
        } elseif (-not $target -or (HashFile $item.Target) -ne $saved.OldHash) {
            throw "Original package not found: $($item.Target)"
        }
    }
    foreach ($move in $moves) { [IO.File]::Move($move[0], $move[1]) }
    [IO.File]::Delete($journal)
    try { CleanStage $State.Stage $plan }
    catch { [Console]::Error.WriteLine("Package restored. Temporary files were kept: $_") }
}

$lock = $null
$plan = $null
$ownStage = $false
$pending = $false
try {
    PlainDirectory $build
    $lockFile = Join-Path $build '.pack-publish.lock'
    $null = RegularFile $lockFile
    $lock = [IO.File]::Open($lockFile, 'OpenOrCreate', 'ReadWrite', 'None')
    if ($null -ne (Attributes $dist)) { PlainDirectory $dist }
    if (RegularFile $journal) {
        Restore (ReadJournal)
    }

    $format = 'SNIPLITE_PACK_2'
    $plan = @(Plan $Stage $Version $format)
    $stageDir = Join-Path $build $Stage
    if ([IO.Directory]::GetFileSystemEntries($stageDir).Length -ne $plan.Count) {
        throw "Unexpected files in the package stage: $stageDir"
    }
    foreach ($item in $plan) {
        if (-not (RegularFile $item.New) -or (RegularFile $item.Old)) {
            throw "Invalid package stage: $($item.New)"
        }
    }
    $ownStage = $true
    $entries = @(
        foreach ($item in $plan) {
            $oldHash = ''
            if (RegularFile $item.Target) {
                $file = [IO.File]::Open($item.Target, 'Open', 'Read', 'None')
                try { $oldHash = HashStream $file }
                finally { $file.Dispose() }
            }
            [pscustomobject]@{ NewHash = HashFile $item.New; OldHash = $oldHash }
        }
    )
    $state = [pscustomobject]@{ Format = $format; Stage = $Stage; Version = $Version; Entries = $entries }
    $null = [IO.Directory]::CreateDirectory($dist)
    $null = [IO.Directory]::CreateDirectory((Join-Path $stageDir 'previous'))
    $record = Join-Path $stageDir 'transaction'
    $file = [IO.File]::Open($record, 'CreateNew', 'Write', 'None')
    try {
        $lines = @($format, $Stage, $Version)
        foreach ($entry in $entries) {
            $old = if ($entry.OldHash) { $entry.OldHash } else { '-' }
            $lines += "$old $($entry.NewHash)"
        }
        $bytes = [Text.Encoding]::UTF8.GetBytes(($lines -join [Environment]::NewLine))
        $file.Write($bytes, 0, $bytes.Length)
        $file.Flush($true)
    } finally { $file.Dispose() }
    [IO.File]::Move($record, $journal)
    $pending = $true
    for ($i = 0; $i -lt $plan.Count; $i++) {
        $item = $plan[$i]
        if ($entries[$i].OldHash) {
            if (-not (RegularFile $item.Target) -or (HashFile $item.Target) -ne $entries[$i].OldHash) {
                throw "Package changed during publication: $($item.Target)"
            }
            [IO.File]::Move($item.Target, $item.Old)
        }
        [IO.File]::Move($item.New, $item.Target)
    }
    [IO.File]::Delete($journal)
    $pending = $false
    try { CleanStage $Stage $plan }
    catch { [Console]::Error.WriteLine("Packages published. Temporary files were kept: $_") }
} catch {
    [Console]::Error.WriteLine("Package publication failed: $_")
    if ($pending) {
        try { Restore $state }
        catch { [Console]::Error.WriteLine("Rollback is pending at $journal. Previous files were retained: $_") }
    } elseif ($ownStage) {
        try { CleanStage $Stage $plan }
        catch { [Console]::Error.WriteLine("Temporary files were kept: $_") }
    }
    exit 1
} finally {
    if ($null -ne $lock) { $lock.Dispose() }
}
