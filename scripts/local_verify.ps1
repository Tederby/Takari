param(
    [string]$Msys2Root = "",
    [switch]$CoreOnly
)

$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Push-Location $repoRoot
try {
    $errors = New-Object System.Collections.Generic.List[string]

    Write-Output "[1/6] Checking local #include resolution across src/ and tests/..."
    Get-ChildItem -Recurse -File src,tests -Include *.hpp,*.cpp | ForEach-Object {
        $file = $_
        Select-String -Path $file.FullName -Pattern '#include\s+"([^"]+)"' | ForEach-Object {
            $inc = $_.Matches[0].Groups[1].Value
            if ($inc -notlike '*.moc') {
                $candidate = Join-Path "src" $inc
                if (-not (Test-Path $candidate)) {
                    $errors.Add("Missing local include `"$inc`" in $($file.FullName)")
                }
            }
        }
    }

    Write-Output "[2/6] Checking CMakeLists.txt 1:1 sync with src/**/*.cpp..."
    $cmake = Get-Content CMakeLists.txt -Raw
    Get-ChildItem -Recurse -File src -Include *.cpp | ForEach-Object {
        $rel = $_.FullName.Replace($repoRoot + '\', '').Replace('\', '/')
        if ($cmake -notmatch [regex]::Escape($rel)) {
            $errors.Add("Source file not listed in CMakeLists.txt: $rel")
        }
    }
    [regex]::Matches($cmake, 'src/[A-Za-z0-9_/\.]+\.cpp') | ForEach-Object {
        if (-not (Test-Path $_.Value)) {
            $errors.Add("CMakeLists.txt references missing file: $($_.Value)")
        }
    }

    Write-Output "[3/6] Checking src/core/ purity and Qt 6.4 MOC guards..."
    Get-ChildItem -Recurse -File src/core -Include *.hpp,*.cpp | ForEach-Object {
        if (Select-String -Path $_.FullName -Pattern '#include\s*<Q') {
            $errors.Add("Forbidden Qt include in src/core/: $($_.FullName)")
        }
    }
    Get-ChildItem -Recurse -File src -Include *.hpp | ForEach-Object {
        $raw = [System.IO.File]::ReadAllText($_.FullName, [System.Text.Encoding]::UTF8)
        if ($raw -match 'Q_OBJECT' -and $raw -match '#include\s*<compare>') {
            $errors.Add("Forbidden #include <compare> in Q_OBJECT header: $($_.FullName)")
        }
    }

    Write-Output "[4/6] Checking critical CI/runtime invariants..."
    if (-not (Select-String -Path src\ui\panels\ProgramMonitorPanel.cpp -Pattern 'QLatin1String\("offscreen"\)')) {
        $errors.Add("Missing offscreen QPA workaround in src/ui/panels/ProgramMonitorPanel.cpp")
    }
    if (-not (Select-String -Path src\main.cpp -Pattern 'setlocale\(LC_NUMERIC,\s*"C"\)')) {
        $errors.Add("Missing std::setlocale(LC_NUMERIC, `"C`") in src/main.cpp")
    }
    if (-not (Select-String -Path src\main.cpp -Pattern 'QSurfaceFormat::setDefaultFormat')) {
        $errors.Add("Missing QSurfaceFormat::setDefaultFormat in src/main.cpp")
    }
    if (-not (Select-String -Path CMakeLists.txt -Pattern 'aegicut_libmpv')) {
        $errors.Add("Missing aegicut_libmpv pkg-config fallback in CMakeLists.txt")
    }

    if ($errors.Count -gt 0) {
        Write-Output ""
        Write-Output "STATIC CHECKS FAILED ($($errors.Count) issue(s)):"
        foreach ($e in $errors) { Write-Output "  - $e" }
        exit 1
    }

    $coreSources = @(Get-ChildItem -File src/core -Filter *.cpp | Sort-Object Name | ForEach-Object { "src/core/$($_.Name)" })

    if ($CoreOnly) {
        Write-Output "[5/6] Pure-core strict C++20 syntax check ($($coreSources.Count) units)..."
        & g++ -std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wnon-virtual-dtor -Werror -fsyntax-only -Isrc @coreSources
        if ($LASTEXITCODE -ne 0) {
            throw "g++ strict check failed on src/core/ (exit code $LASTEXITCODE)"
        }

        Write-Output "[6/6] Configure and build AEGICUT_CORE_ONLY..."
        & cmake -S . -B build/core-only -G Ninja -DAEGICUT_CORE_ONLY=ON
        if ($LASTEXITCODE -ne 0) { throw "CMake core-only configure failed (exit code $LASTEXITCODE)" }
        & cmake --build build/core-only
        if ($LASTEXITCODE -ne 0) { throw "CMake core-only build failed (exit code $LASTEXITCODE)" }
        if (Test-Path "build/core-only/test_ass_core.exe") {
            & ctest --test-dir build/core-only --output-on-failure
            if ($LASTEXITCODE -ne 0) { throw "CTest core-only failed (exit code $LASTEXITCODE)" }
        }

        Write-Output "LOCAL VERIFY (CORE-ONLY) PASSED"
        exit 0
    }

    # Resolve MSYS2 installation for full windows-ucrt64 preset
    $resolvedMsys2 = $Msys2Root
    if ([string]::IsNullOrWhiteSpace($resolvedMsys2) -and -not [string]::IsNullOrWhiteSpace($env:MSYS2_ROOT)) {
        $resolvedMsys2 = $env:MSYS2_ROOT
    }
    if ([string]::IsNullOrWhiteSpace($resolvedMsys2)) {
        foreach ($candidate in @("D:\msys64", "C:\msys64")) {
            if (Test-Path (Join-Path $candidate "usr\bin\bash.exe") -ErrorAction SilentlyContinue) {
                $resolvedMsys2 = $candidate
                break
            }
        }
    }

    if ([string]::IsNullOrWhiteSpace($resolvedMsys2) -or -not (Test-Path (Join-Path $resolvedMsys2 "usr\bin\bash.exe"))) {
        throw "MSYS2 UCRT64 not found (checked -Msys2Root, `$env:MSYS2_ROOT, D:\msys64, C:\msys64). Install MSYS2 UCRT64 or run with -CoreOnly."
    }

    $bashExe = Join-Path $resolvedMsys2 "usr\bin\bash.exe"
    $drive = $repoRoot.Substring(0, 1).ToLowerInvariant()
    $rest = $repoRoot.Substring(2).Replace('\', '/')
    $posixRepoRoot = "/$drive$rest"
    $coreListArg = ($coreSources -join ' ')

    $prevMsystem = $env:MSYSTEM
    try {
        $env:MSYSTEM = "UCRT64"

        Write-Output "[5/6] Pure-core strict C++20 syntax check ($($coreSources.Count) units via MSYS2 UCRT64)..."
        & $bashExe -lc "cd '$posixRepoRoot' && g++ -std=c++20 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wnon-virtual-dtor -Werror -fsyntax-only -Isrc $coreListArg"
        if ($LASTEXITCODE -ne 0) {
            throw "g++ strict check failed on src/core/ (exit code $LASTEXITCODE)"
        }

        Write-Output "[6/6] Configure, build, and run CTest (windows-ucrt64)..."
        & $bashExe -lc "cd '$posixRepoRoot' && cmake --preset windows-ucrt64 && cmake --build --preset windows-ucrt64 && QT_QPA_PLATFORM=offscreen ctest --preset windows-ucrt64 --output-on-failure"
        if ($LASTEXITCODE -ne 0) {
            throw "windows-ucrt64 configure/build/ctest failed (exit code $LASTEXITCODE)"
        }
    } finally {
        $env:MSYSTEM = $prevMsystem
    }

    Write-Output "LOCAL VERIFY PASSED (static invariants + pure-core check + windows-ucrt64 build & ctest)"
} finally {
    Pop-Location
}
