<#
.SYNOPSIS
    CI/CD runner script for misra_checker.exe (designed for GitLab CI / .gitlab-ci.yml).

.DESCRIPTION
    Scans a target C++ directory with misra_checker.exe while supporting file,
    wildcard, and directory exclusions at both translation-unit discovery time
    and violation report filtering time (so excluded headers such as `test.h`
    or `*.h` included by `.cpp` files are also excluded from the final report).

.PARAMETER ScanDir
    Full (or relative) path to the directory to scan.

.PARAMETER Exclude
    One or more exclusion patterns (array of strings, or comma/semicolon-separated string).
    Supported formats:
      - Specific filename:  "test.h", "legacy.cpp"
      - Wildcard pattern:   "*.h", "test_*.cpp", "*\mock\*"
      - Directory/subpath:  "\src\test\exclude", "src/test/exclude", "C:\repo\src\test\exclude"

.PARAMETER CheckerExe
    Path to misra_checker.exe. Defaults to build\Release\Release\misra_checker.exe.

.PARAMETER OutputFile
    Path to the output report file (default: misra_output.html).

.PARAMETER CompileCommandsDir
    Optional path to a directory containing compile_commands.json (passed via -p).

.PARAMETER ExtraCompilerArgs
    Additional compiler flags passed after `--` when no compile_commands.json is used
    (default: -std=c++17).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\run_misra_ci.ps1 -ScanDir "C:\repo\src" -Exclude "test.h","*.hpp","\src\test\exclude"
#>

[CmdletBinding()]
param(
    [Parameter(Mandatory = $true, Position = 0)]
    [string]$ScanDir,

    [Parameter(Mandatory = $false, Position = 1)]
    [string[]]$Exclude = @(),

    [Parameter(Mandatory = $false)]
    [string]$CheckerExe = "",

    [Parameter(Mandatory = $false)]
    [string]$OutputFile = "misra_output.html",

    [Parameter(Mandatory = $false)]
    [string]$CompileCommandsDir = "",

    [Parameter(Mandatory = $false)]
    [string[]]$ExtraCompilerArgs = @("-std=c++17")
)

$ErrorActionPreference = "Stop"

# ── 1. Resolve paths ──────────────────────────────────────────────────────────
$ScriptRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
if (-not (Test-Path -LiteralPath $ScanDir -PathType Container)) {
    Write-Error "ScanDir does not exist or is not a directory: '$ScanDir'"
    exit 2
}
$ScanDirFull = [System.IO.Path]::GetFullPath((Resolve-Path -LiteralPath $ScanDir).Path).TrimEnd('\', '/')

# Load misra_output_folder from .env (if -OutputFile was not explicitly provided)
function Read-MisraOutputFolderFromEnv {
    param([string[]]$CandidateEnvFiles)
    foreach ($envFile in $CandidateEnvFiles) {
        if ([string]::IsNullOrWhiteSpace($envFile) -or -not (Test-Path -LiteralPath $envFile -PathType Leaf)) {
            continue
        }
        foreach ($rawLine in (Get-Content -LiteralPath $envFile -Encoding UTF8)) {
            $trimmed = $rawLine.Trim()
            if ([string]::IsNullOrWhiteSpace($trimmed) -or $trimmed.StartsWith('#')) {
                continue
            }
            if ($trimmed -match '^(?:export\s+)?misra_output_folder\s*=\s*(.*)$') {
                $val = $Matches[1].Trim()
                if (($val.Length -ge 2) -and
                    (($val.StartsWith('"') -and $val.EndsWith('"')) -or
                    ($val.StartsWith("'") -and $val.EndsWith("'")))) {
                    $val = $val.Substring(1, $val.Length - 2).Trim()
                }
                if (-not [string]::IsNullOrWhiteSpace($val)) {
                    return $val
                }
            }
        }
    }
    if (-not [string]::IsNullOrWhiteSpace($env:misra_output_folder)) {
        return $env:misra_output_folder.Trim()
    }
    return ""
}

if (-not $PSBoundParameters.ContainsKey('OutputFile')) {
    $EnvCandidates = @(
        (Join-Path (Get-Location).Path ".env"),
        (Join-Path $ScriptRoot ".env")
    )
    $MisraOutputFolder = Read-MisraOutputFolderFromEnv -CandidateEnvFiles $EnvCandidates
    if (-not [string]::IsNullOrWhiteSpace($MisraOutputFolder)) {
        $OutputFile = Join-Path $MisraOutputFolder "misra_output.html"
    }
}

if ([System.IO.Path]::IsPathRooted($OutputFile)) {
    $OutputFileFull = [System.IO.Path]::GetFullPath($OutputFile)
}
else {
    $OutputFileFull = [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path $OutputFile))
}

if ([string]::IsNullOrWhiteSpace($CheckerExe)) {
    $Candidates = @(
        (Join-Path $ScriptRoot "build\Release\Release\misra_checker.exe"),
        (Join-Path $ScriptRoot "build\Release\misra_checker.exe"),
        (Join-Path $ScriptRoot "misra_checker.exe")
    )
    foreach ($c in $Candidates) {
        if (Test-Path -LiteralPath $c -PathType Leaf) {
            $CheckerExe = (Resolve-Path -LiteralPath $c).Path
            break
        }
    }
}
if ([string]::IsNullOrWhiteSpace($CheckerExe) -or -not (Test-Path -LiteralPath $CheckerExe -PathType Leaf)) {
    Write-Error "Could not locate misra_checker.exe. Build the project first or pass -CheckerExe."
    exit 2
}

# Built-in default exclusions for .cxx/.hpp files, Qt, MSVC, Windows SDK,
# third-party dependencies, and build folders. Project .h header files
# belonging to the configured project root are NOT excluded.
$DefaultDirectoryExcludes = @(
    "*.cxx",
    "*.hpp",
    "\third_party\",
    "\thirdparty\",
    "\3rdparty\",
    "\3rd_party\",
    "\external\",
    "\extern\",
    "\vendor\",
    "\vendors\",
    "\deps\",
    "\dependencies\",
    "\vcpkg\",
    "\vcpkg_installed\",
    "\conan\",
    "\.conan\",
    "\build\",
    "\CMakeFiles\",
    "\Qt\",
    "\Qt5\",
    "\Qt6\",
    "\Windows Kits\",
    "\Microsoft Visual Studio\",
    "\Microsoft SDKs\"
)

# Flatten comma/semicolon-separated exclusion strings so GitLab CI variables work seamlessly.
$NormalizedExcludes = New-Object System.Collections.Generic.List[string]
foreach ($item in ($DefaultDirectoryExcludes + $Exclude)) {
    if ([string]::IsNullOrWhiteSpace($item)) { continue }
    foreach ($part in ($item -split '[,;]')) {
        $trimmed = $part.Trim()
        if (-not [string]::IsNullOrWhiteSpace($trimmed)) {
            $normPat = ($trimmed -replace '/', '\')
            if (-not $NormalizedExcludes.Contains($normPat)) {
                $NormalizedExcludes.Add($normPat)
            }
        }
    }
}

function Resolve-CanonicalPath {
    param(
        [string]$FilePath,
        [string]$RootDir
    )
    if ([string]::IsNullOrWhiteSpace($FilePath)) { return "" }
    $FullFile = $FilePath
    if (-not [System.IO.Path]::IsPathRooted($FullFile)) {
        $CandidateFromPwd = Join-Path (Get-Location).Path $FullFile
        $CandidateFromRoot = Join-Path $RootDir $FullFile
        if (Test-Path -LiteralPath $CandidateFromPwd) {
            $FullFile = [System.IO.Path]::GetFullPath($CandidateFromPwd)
        }
        elseif (Test-Path -LiteralPath $CandidateFromRoot) {
            $FullFile = [System.IO.Path]::GetFullPath($CandidateFromRoot)
        }
        else {
            $FullFile = [System.IO.Path]::GetFullPath($CandidateFromPwd)
        }
    }
    else {
        $FullFile = [System.IO.Path]::GetFullPath($FullFile)
    }
    return ($FullFile -replace '/', '\')
}

# ── 2. Helper: Check whether a file path matches any exclusion rule ───────────
function Test-FileExcluded {
    param(
        [string]$FilePath,
        [string]$RootDir,
        [System.Collections.Generic.List[string]]$Patterns
    )
    $FullNorm = Resolve-CanonicalPath -FilePath $FilePath -RootDir $RootDir
    if ([string]::IsNullOrWhiteSpace($FullNorm)) { return $false }

    if ($Patterns.Count -eq 0) { return $false }
    $FileName = [System.IO.Path]::GetFileName($FullNorm)

    # Relative path from $RootDir (with and without leading backslash)
    $RelNoLead = $FullNorm
    if ($FullNorm.StartsWith($RootDir, [System.StringComparison]::OrdinalIgnoreCase)) {
        $RelNoLead = $FullNorm.Substring($RootDir.Length).TrimStart('\')
    }
    $RelWithLead = "\" + $RelNoLead

    foreach ($pat in $Patterns) {
        $hasWildcard = ($pat.IndexOf('*') -ge 0) -or ($pat.IndexOf('?') -ge 0)
        $hasSlash = $pat.IndexOf('\') -ge 0

        if ($hasWildcard) {
            if ($hasSlash) {
                if (($RelWithLead -like $pat) -or ($RelNoLead -like $pat) -or ($FullNorm -like $pat) -or ($RelWithLead -like "*$pat*")) {
                    return $true
                }
            }
            else {
                # Filename wildcard, e.g. "*.h" or "test_*.cpp"
                if ($FileName -like $pat) {
                    return $true
                }
            }
        }
        elseif (-not $hasSlash) {
            # Exact filename or single directory segment, e.g. "test.h"
            if ($FileName -ieq $pat) {
                return $true
            }
            if ($RelWithLead -imatch ("(^|\\)" + [regex]::Escape($pat) + "(\\|$)")) {
                return $true
            }
        }
        else {
            # Directory path or relative/full path, e.g. "\src\test\exclude"
            $cleanPat = $pat.Trim('\')
            if ([string]::IsNullOrWhiteSpace($cleanPat)) { continue }

            # Match against full path if pattern is rooted
            if ([System.IO.Path]::IsPathRooted($pat) -and -not $pat.StartsWith("\")) {
                $patFull = [System.IO.Path]::GetFullPath($pat).TrimEnd('\')
                if (($FullNorm -ieq $patFull) -or $FullNorm.StartsWith("$patFull\", [System.StringComparison]::OrdinalIgnoreCase)) {
                    return $true
                }
            }

            # Match against relative path prefix or subpath segment
            if (($RelNoLead -ieq $cleanPat) -or
                $RelNoLead.StartsWith("$cleanPat\", [System.StringComparison]::OrdinalIgnoreCase) -or
                ($RelWithLead -imatch ("\\" + [regex]::Escape($cleanPat) + "(\\|$)")) -or
                ($FullNorm -imatch ("\\" + [regex]::Escape($cleanPat) + "(\\|`$)"))) {
                return $true
            }
        }
    }

    return $false
}

# ── 3. Discover C/C++ translation units & filter excluded files ───────────────
$SourceExtensions = @(".cpp", ".c", ".cc")
$AllSources = Get-ChildItem -LiteralPath $ScanDirFull -Recurse -File |
Where-Object { $SourceExtensions -contains $_.Extension.ToLowerInvariant() }

$IncludedSources = New-Object System.Collections.Generic.List[string]
foreach ($src in $AllSources) {
    if (-not (Test-FileExcluded -FilePath $src.FullName -RootDir $ScanDirFull -Patterns $NormalizedExcludes)) {
        $IncludedSources.Add($src.FullName)
    }
}

Write-Host "================================================================"
Write-Host "  MISRA C++:2008 CI/CD Runner"
Write-Host "  Scan Directory : $ScanDirFull"
Write-Host "  Exclusions     : $(if ($NormalizedExcludes.Count -gt 0) { $NormalizedExcludes -join ', ' } else { '(none)' })"
Write-Host "  Source Files   : $($IncludedSources.Count) of $($AllSources.Count) selected"
Write-Host "================================================================"

if ($IncludedSources.Count -eq 0) {
    Write-Host "No C/C++ source files remaining to analyze after exclusions."
    exit 0
}

# ── 4. Build misra_checker.exe argument list ──────────────────────────────────
$TempReport = [System.IO.Path]::GetTempFileName()
$CmdArgs = New-Object System.Collections.Generic.List[string]
foreach ($s in $IncludedSources) {
    $CmdArgs.Add($s)
}
$CmdArgs.Add("--project-root=$ScanDirFull")
$CmdArgs.Add("--output=$TempReport")

if (-not [string]::IsNullOrWhiteSpace($CompileCommandsDir)) {
    $CmdArgs.Add("-p")
    $CmdArgs.Add($CompileCommandsDir)
}
else {
    $CmdArgs.Add("--")
    foreach ($arg in $ExtraCompilerArgs) {
        $CmdArgs.Add($arg)
    }
    $CmdArgs.Add("-I$ScanDirFull")
}

# ── 5. Execute misra_checker.exe ──────────────────────────────────────────────
$prevEAP = $ErrorActionPreference
$ErrorActionPreference = "Continue"
& $CheckerExe @CmdArgs > $null 2>&1
$ErrorActionPreference = $prevEAP

if (-not (Test-Path -LiteralPath $TempReport -PathType Leaf)) {
    Write-Error "misra_checker.exe did not produce a report file."
    exit 2
}

# ── 6. Filter excluded files (e.g. excluded .h headers) from the report ──────
$RawReportLines = Get-Content -LiteralPath $TempReport -Encoding UTF8
Remove-Item -LiteralPath $TempReport -Force -ErrorAction SilentlyContinue

function ConvertTo-HtmlEscaped {
    param([AllowEmptyString()][string]$Text)
    if ($null -eq $Text) { return "" }
    return $Text.Replace('&', '&amp;').Replace('<', '&lt;').Replace('>', '&gt;').Replace('"', '&quot;')
}

function ConvertFrom-HtmlEscaped {
    param([AllowEmptyString()][string]$Text)
    if ($null -eq $Text) { return "" }
    return $Text.Replace('&quot;', '"').Replace('&lt;', '<').Replace('&gt;', '>').Replace('&amp;', '&')
}

$ReportLines = New-Object System.Collections.Generic.List[string]
foreach ($rawLine in $RawReportLines) {
    $cleaned = $rawLine -replace '^\s*<pre>', '' -replace '</pre>\s*$', ''
    $ReportLines.Add((ConvertFrom-HtmlEscaped -Text $cleaned))
}

# Static rule-definition lookup table sourced from misra_definitions.txt
$MisraRuleDefinitions = @{
    "MISRA-0-1-1"  = "Unreachable Code"
    "MISRA-0-1-3"  = "Unused Variables"
    "MISRA-0-1-6"  = "Unused Assignments"
    "MISRA-0-1-7"  = "Ignored Return Values"
    "MISRA-0-1-8"  = "Side-Effect-Free Functions"
    "MISRA-0-1-9"  = "Dead Operations"
    "MISRA-0-1-10" = "Unused Defined Functions"
    "MISRA-2-10-1" = "Typographically Unambiguous Identifiers"
    "MISRA-2-10-2" = "Identifier Hiding Across Nested Scopes"
    "MISRA-2-10-3" = "Unique ``typedef`` Identifiers"
    "MISRA-2-10-4" = "Unique Class, Union, or Enum Identifiers"
    "MISRA-2-10-6" = "Type vs. Object/Function Identifier in the Same Scope"
    "MISRA-3-1-1"  = "Header File Inclusion Without ODR Violations"
    "MISRA-3-2-2"  = "One Definition Rule Token-Diff Detection"
    "MISRA-3-2-3"  = "Single-File Declaration of External Objects"
    "MISRA-3-9-1"  = "Token-for-Token Identical Types Across Declarations"
    "MISRA-5-0-4"  = "Implicit Integral Conversions Changing Signedness"
    "MISRA-5-0-6"  = "Implicit Conversions Reducing Underlying Type Size"
    "MISRA-5-0-8"  = "Explicit Conversions Widening a ``cvalue`` Expression"
    "MISRA-5-2-4"  = "C-Style and Functional Notation Casts"
    "MISRA-5-3-1"  = "Boolean Operands for ``!``, ``&&``, and ``||``"
    "MISRA-6-2-1"  = "Assignment Operators in Sub-Expressions"
    "MISRA-6-4-5"  = "Unconditional ``throw`` or ``break`` Terminating Switch Clauses"
    "MISRA-6-5-1"  = "Single Non-Floating Loop Counter in ``for`` Loops"
    "MISRA-6-6-5"  = "Single Point of Exit at the End of a Function"
    "MISRA-7-1-1"  = "Variables Not Modified Shall Be ``const`` Qualified"
    "MISRA-7-3-1"  = "Global Namespace Declarations"
    "MISRA-9-3-1"  = "``const`` Member Functions Returning Non-``const`` Pointers or References to Class Data"
    "MISRA-9-3-3"  = "Member Functions That Can Be Made ``static`` or ``const``"
    "MISRA-9-5-1"  = "Unions Shall Not Be Used"
    "MISRA-11-0-1" = "Member Data in Non-POD Class Types Shall Be Private"
    "MISRA-15-3-5" = "Class Type Exceptions Shall Be Caught by Reference"
    "MISRA-15-3-6" = "Exception Handlers Ordered from Most-Derived to Base Class"
    "MISRA-15-3-7" = "Ellipsis (``catch-all``) Handler Shall Occur Last"
    "MISRA-15-5-1" = "Class Destructors Shall Not Exit with an Exception"
    "MISRA-16-0-1" = "``#include`` Directives Preceded Only by Preprocessor Directives or Comments"
    "MISRA-16-0-6" = "Parenthesization of Function-Like Macro Parameters"
    "MISRA-16-2-1" = "``#define`` and ``#ifndef`` Directives Used Only for Include Guards"
    "MISRA-18-4-1" = "Dynamic Heap Memory Allocation Shall Not Be Used"
}

function Get-MisraRuleDefinition {
    param([string]$RuleId)
    if ($MisraRuleDefinitions.ContainsKey($RuleId)) {
        return $MisraRuleDefinitions[$RuleId]
    }
    return $RuleId
}

function Get-NormalizedMisraRuleId {
    param([string]$RuleId)
    if ($RuleId.StartsWith("MISRA-")) {
        return "MISRA " + $RuleId.Substring(6)
    }
    return $RuleId
}

# Parse confirmed violations, excluded findings, failed files, and rule summary from the generated report,
# canonicalizing file paths and collapsing duplicate (file, line) entries.
$TagLine = ""
$RegisteredRules = New-Object System.Collections.Generic.List[string]
$FailedFileLines = New-Object System.Collections.Generic.List[string]
$KeptViolations = New-Object System.Collections.Generic.List[PSCustomObject]
$KeptExcluded = New-Object System.Collections.Generic.List[PSCustomObject]
$SeenFileLines = @{}
$SeenExcludedKeys = @{}
$RuleCounts = @{}
$ExcludedRuleCounts = @{}

$Section = "header"
$CurrentViolationFile = ""
$CurrentExcludedFile = ""
for ($i = 0; $i -lt $ReportLines.Count; $i++) {
    $line = $ReportLines[$i]
    if ($line -match '^\s*Tag:\s*(.+)$') {
        $TagLine = $line
    }
    elseif ($line -match '^Failed / Timed-out files \(\d+\):') {
        $Section = "failed_files"
        continue
    }
    elseif ($line -match '^\[\d+\]\s+MISRA C\+\+ 2008 \(MISRA2008\)') {
        $Section = "summary"
        continue
    }
    elseif ($line -match '^Summary by rule:') {
        $Section = "summary"
        continue
    }
    elseif ($line -match '^(?:Confirmed Findings.*)?Violations \(\d+\):') {
        $Section = "violations"
        $CurrentViolationFile = ""
        $i++ # skip dashed separator
        continue
    }
    elseif ($line -match '^Confirmed Findings:\s*No violations found\.') {
        $Section = "after_violations"
        continue
    }
    elseif ($line -match '^Excluded Findings \(\d+\):') {
        $Section = "excluded"
        $CurrentExcludedFile = ""
        $i++ # skip dashed separator
        continue
    }

    if ($Section -eq "failed_files") {
        if ([string]::IsNullOrWhiteSpace($line)) {
            $Section = "header"
            continue
        }
        $FailedFileLines.Add($line)
    }
    elseif ($Section -eq "violations") {
        if ($line -match '^-{10,}$') {
            $Section = "after_violations"
            continue
        }
        if ($line -match '^(\d+):\s+(.+)\s+\[([A-Z0-9\-]+)\]\s*$') {
            $vLine = $Matches[1]
            $vMsg = $Matches[2].Trim()
            $vRule = $Matches[3]
            if (-not [string]::IsNullOrWhiteSpace($CurrentViolationFile)) {
                $fileLineKey = "$($CurrentViolationFile.ToLowerInvariant()):$vLine"
                if (-not $SeenFileLines.ContainsKey($fileLineKey) -and
                    -not (Test-FileExcluded -FilePath $CurrentViolationFile -RootDir $ScanDirFull -Patterns $NormalizedExcludes)) {
                    $SeenFileLines[$fileLineKey] = $true
                    $KeptViolations.Add([PSCustomObject]@{
                            FilePath    = $CurrentViolationFile
                            FindingLine = "${vLine}: ${vMsg} [${vRule}]"
                            RuleId      = $vRule
                        })
                }
            }
        }
        elseif (-not [string]::IsNullOrWhiteSpace($line)) {
            $CurrentViolationFile = Resolve-CanonicalPath -FilePath $line.Trim() -RootDir $ScanDirFull
        }
    }
    elseif ($Section -eq "excluded") {
        if ($line -match '^-{10,}$') {
            $Section = "after_excluded"
            continue
        }
        if ($line.Trim() -eq "None.") {
            continue
        }
        if ($line -match '^(\d+):\s+(.+)\s+\[([A-Z0-9\-]+)\]\s*$') {
            $vLine = $Matches[1]
            $vText = $Matches[2].Trim()
            $vRule = $Matches[3]
            if (-not [string]::IsNullOrWhiteSpace($CurrentExcludedFile)) {
                $exKey = "$($CurrentExcludedFile.ToLowerInvariant()):${vLine}:${vRule}"
                if (-not $SeenExcludedKeys.ContainsKey($exKey) -and
                    -not (Test-FileExcluded -FilePath $CurrentExcludedFile -RootDir $ScanDirFull -Patterns $NormalizedExcludes)) {
                    $SeenExcludedKeys[$exKey] = $true
                    $KeptExcluded.Add([PSCustomObject]@{
                            FilePath    = $CurrentExcludedFile
                            FindingLine = "${vLine}: ${vText} [${vRule}]"
                            RuleId      = $vRule
                        })
                }
            }
        }
        elseif (-not [string]::IsNullOrWhiteSpace($line)) {
            $CurrentExcludedFile = Resolve-CanonicalPath -FilePath $line.Trim() -RootDir $ScanDirFull
        }
    }
    elseif ($Section -eq "summary") {
        if ([string]::IsNullOrWhiteSpace($line)) {
            $Section = "after_summary"
            continue
        }
        if ($line -match '^\[\d+\]\s+.+\((MISRA)\s+([0-9\-]+)\)\s*$') {
            $rId = "MISRA-" + $Matches[2]
            if (-not $RuleCounts.ContainsKey($rId)) {
                $RegisteredRules.Add($rId)
                $RuleCounts[$rId] = 0
            }
        }
        elseif ($line -match '^\[\d+\]\s+.+\(([^()]+)\)\s*$') {
            $rId = $Matches[1].Trim()
            if (-not $RuleCounts.ContainsKey($rId)) {
                $RegisteredRules.Add($rId)
                $RuleCounts[$rId] = 0
            }
        }
        elseif ($line -match '^\s*(MISRA-[0-9\-]+)\s+\d+\s+violation') {
            $rId = $Matches[1]
            if (-not $RuleCounts.ContainsKey($rId)) {
                $RegisteredRules.Add($rId)
                $RuleCounts[$rId] = 0
            }
        }
    }
}

foreach ($v in $KeptViolations) {
    if ($RuleCounts.ContainsKey($v.RuleId)) {
        $RuleCounts[$v.RuleId]++
    }
    else {
        $RegisteredRules.Add($v.RuleId)
        $RuleCounts[$v.RuleId] = 1
    }
}

foreach ($ev in $KeptExcluded) {
    if ($ExcludedRuleCounts.ContainsKey($ev.RuleId)) {
        $ExcludedRuleCounts[$ev.RuleId]++
    }
    else {
        $ExcludedRuleCounts[$ev.RuleId] = 1
    }
}

# Reconstruct the filtered report
$OutLines = New-Object System.Collections.Generic.List[string]
$OutLines.Add("================================================================")
$OutLines.Add("  MISRA C++:2008 Static Analysis Report")
if (-not [string]::IsNullOrWhiteSpace($TagLine)) {
    $OutLines.Add($TagLine)
}
$OutLines.Add("================================================================")
$OutLines.Add("")
$OutLines.Add("Scanned files ($($IncludedSources.Count)):")
foreach ($s in $IncludedSources) {
    $OutLines.Add("  $s")
}
$OutLines.Add("")

if ($FailedFileLines.Count -gt 0) {
    $OutLines.Add("Failed / Timed-out files ($($FailedFileLines.Count)):")
    foreach ($fl in $FailedFileLines) {
        $OutLines.Add($fl)
    }
    $OutLines.Add("")
}

# Summary by rule section (placed after Failed / Timed-out files and before Confirmed Findings)
$OutLines.Add("[$($KeptViolations.Count)] MISRA C++ 2008 (MISRA2008)")
foreach ($rId in $RegisteredRules) {
    $cnt = $RuleCounts[$rId]
    $def = Get-MisraRuleDefinition -RuleId $rId
    $normId = Get-NormalizedMisraRuleId -RuleId $rId
    $OutLines.Add("[$cnt] $def ($normId)")
}
$OutLines.Add("")

if ($KeptViolations.Count -eq 0) {
    $OutLines.Add("Confirmed Findings: No violations found.")
    $OutLines.Add("")
}
else {
    $OutLines.Add("Confirmed Findings $([char]0x2014) Violations ($($KeptViolations.Count)):")
    $OutLines.Add(("-" * 72))
    $GroupedConfirmedOrder = New-Object System.Collections.Generic.List[string]
    $GroupedConfirmedMap = @{}
    $GroupedConfirmedDisplay = @{}
    foreach ($v in $KeptViolations) {
        $normKey = ($v.FilePath -replace '/', '\').ToLowerInvariant()
        if (-not $GroupedConfirmedMap.ContainsKey($normKey)) {
            $GroupedConfirmedOrder.Add($normKey)
            $GroupedConfirmedDisplay[$normKey] = $v.FilePath
            $GroupedConfirmedMap[$normKey] = New-Object System.Collections.Generic.List[string]
        }
        $GroupedConfirmedMap[$normKey].Add($v.FindingLine)
    }
    for ($gi = 0; $gi -lt $GroupedConfirmedOrder.Count; $gi++) {
        if ($gi -gt 0) {
            $OutLines.Add("")
        }
        $normKey = $GroupedConfirmedOrder[$gi]
        $OutLines.Add($GroupedConfirmedDisplay[$normKey])
        foreach ($fl in $GroupedConfirmedMap[$normKey]) {
            $OutLines.Add($fl)
        }
    }
    $OutLines.Add(("-" * 72))
    $OutLines.Add("")
}

if ($KeptExcluded.Count -eq 0) {
    $OutLines.Add("Excluded Findings (0):")
    $OutLines.Add(("-" * 72))
    $OutLines.Add("  None.")
    $OutLines.Add(("-" * 72))
}
else {
    $OutLines.Add("Excluded Findings ($($KeptExcluded.Count)):")
    $OutLines.Add(("-" * 72))
    $GroupedExcludedOrder = New-Object System.Collections.Generic.List[string]
    $GroupedExcludedMap = @{}
    $GroupedExcludedDisplay = @{}
    foreach ($ev in $KeptExcluded) {
        $normKey = ($ev.FilePath -replace '/', '\').ToLowerInvariant()
        if (-not $GroupedExcludedMap.ContainsKey($normKey)) {
            $GroupedExcludedOrder.Add($normKey)
            $GroupedExcludedDisplay[$normKey] = $ev.FilePath
            $GroupedExcludedMap[$normKey] = New-Object System.Collections.Generic.List[string]
        }
        $GroupedExcludedMap[$normKey].Add($ev.FindingLine)
    }
    for ($gi = 0; $gi -lt $GroupedExcludedOrder.Count; $gi++) {
        if ($gi -gt 0) {
            $OutLines.Add("")
        }
        $normKey = $GroupedExcludedOrder[$gi]
        $OutLines.Add($GroupedExcludedDisplay[$normKey])
        foreach ($fl in $GroupedExcludedMap[$normKey]) {
            $OutLines.Add($fl)
        }
    }
    $OutLines.Add(("-" * 72))
}

if ($KeptExcluded.Count -gt 0) {
    $OutLines.Add("")
    $OutLines.Add("Excluded summary by rule:")
    foreach ($rId in ($ExcludedRuleCounts.Keys | Sort-Object)) {
        $exCnt = $ExcludedRuleCounts[$rId]
        $exItemPlural = if ($exCnt -eq 1) { "" } else { "s" }
        $OutLines.Add(("  {0,-20}{1} excluded finding{2}" -f $rId, $exCnt, $exItemPlural))
    }
}
$totalPlural = if ($KeptViolations.Count -eq 1) { "" } else { "s" }
$exPlural = if ($KeptExcluded.Count -eq 1) { "" } else { "s" }
$OutLines.Add("")
$OutLines.Add("  Total: $($KeptViolations.Count) violation$totalPlural ($($KeptExcluded.Count) excluded finding$exPlural)")
$OutLines.Add("================================================================")

# Console output remains plain text
$OutLines | ForEach-Object { Write-Host $_ }

# Wrap the plain-text report body in the HTML template for file output
$DirName = Split-Path -Leaf $ScanDirFull
if ([string]::IsNullOrWhiteSpace($DirName)) {
    $DirName = $ScanDirFull
}
$EscapedDirName = ConvertTo-HtmlEscaped -Text $DirName
$PlainBody = ($OutLines -join "`n") + "`n"
$EscapedBody = ConvertTo-HtmlEscaped -Text $PlainBody

$HtmlLines = @(
    "<!DOCTYPE html>",
    "<html lang=`"en`">",
    "<head>",
    "  <meta charset=`"UTF-8`">",
    "  <title>Static Analysis for $EscapedDirName</title>",
    "</head>",
    "<body>",
    "  <h1>Static Analysis for $EscapedDirName</h1>",
    "  <p>Total: $($KeptViolations.Count) violations, $($KeptExcluded.Count) excluded findings</p>",
    "  <pre>$EscapedBody</pre>",
    "</body>",
    "</html>"
)

$OutputParentDir = Split-Path -Parent $OutputFileFull
if (-not [string]::IsNullOrWhiteSpace($OutputParentDir) -and -not (Test-Path -LiteralPath $OutputParentDir -PathType Container)) {
    New-Item -ItemType Directory -Path $OutputParentDir -Force | Out-Null
}
$HtmlLines | Set-Content -Path $OutputFileFull -Encoding UTF8
Write-Host ""
Write-Host "Report written to: $OutputFileFull"

if ($KeptViolations.Count -gt 0) {
    exit 1
}
exit 0
