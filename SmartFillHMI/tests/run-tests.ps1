param(
    [string]$QtBin,
    [string]$MingwBin,
    [string]$BuildDirectory
)
$ErrorActionPreference = 'Stop'
$project = Split-Path $PSScriptRoot -Parent
if (!$BuildDirectory) { $BuildDirectory = Join-Path $project 'build-tests' }
if ($QtBin) { $env:Path = $QtBin + ';' + $env:Path }
if ($MingwBin) { $env:Path = $MingwBin + ';' + $env:Path }
$build = (New-Item -ItemType Directory -Force -Path $BuildDirectory).FullName
$suites = @('full_review', 'image', 'report', 'tray', 'regressions')
Push-Location $build
try {
    & qmake.exe (Join-Path $project 'SmartFillHMI.pro') -spec win32-g++ -after 'OBJECTS_DIR=obj' 'MOC_DIR=moc' 'RCC_DIR=rcc' 'DESTDIR=.'
    if ($LASTEXITCODE) { throw 'qmake failed' }
    & mingw32-make.exe -s -f Makefile.Release -j4 'DESTDIR_TARGET=SmartFillHMI.pending'
    if ($LASTEXITCODE) { throw 'Application build failed' }
    $rules = @('include Makefile.Release', '')
    foreach ($suite in $suites) {
        $source = (Join-Path $PSScriptRoot "$suite.cpp").Replace('\', '/')
        $rules += ('{0}.bin: {1} $(OBJECTS)' -f $suite, $source.Replace(' ', '\ '))
        $rules += "`t" + ('$(CXX) $(CXXFLAGS) $(INCPATH) -o {0}.bin "{1}" $(filter-out obj/main.o,$(OBJECTS)) $(LIBS) -mconsole' -f $suite, $source)
    }
    [IO.File]::WriteAllLines((Join-Path $build 'tests.mk'), $rules, (New-Object Text.UTF8Encoding $false))
    & mingw32-make.exe -s -f tests.mk -j2 @($suites | ForEach-Object { "$_.bin" })
    if ($LASTEXITCODE) { throw 'Test compilation failed' }
    $failures = 0
    foreach ($suite in $suites) {
        $run = (New-Item -ItemType Directory -Force -Path (Join-Path $build ("run-$suite-" + [guid]::NewGuid().ToString('N')))).FullName
        $info = New-Object Diagnostics.ProcessStartInfo
        $info.FileName = Join-Path $build "$suite.bin"
        $info.WorkingDirectory = $run
        $info.UseShellExecute = $false
        $info.RedirectStandardOutput = $true
        $info.RedirectStandardError = $true
        $info.EnvironmentVariables['TEMP'] = $run
        $info.EnvironmentVariables['TMP'] = $run
        $info.EnvironmentVariables['SMARTFILL_DATA_DIR'] = $run
        $runtime = Join-Path (Split-Path $project -Parent) 'Windows\Upper'
        if (Test-Path -LiteralPath (Join-Path $runtime 'imageformats')) {
            $info.EnvironmentVariables['SMARTFILL_PACKAGE_BIN'] = $runtime
        } elseif (Test-Path -LiteralPath (Join-Path $project 'bin\imageformats')) {
            $info.EnvironmentVariables['SMARTFILL_PACKAGE_BIN'] = Join-Path $project 'bin'
        } else {
            $info.EnvironmentVariables.Remove('SMARTFILL_PACKAGE_BIN')
        }
        $process = [Diagnostics.Process]::Start($info)
        $output = $process.StandardOutput.ReadToEndAsync()
        $errors = $process.StandardError.ReadToEndAsync()
        if (!$process.WaitForExit(120000)) {
            $process.Kill()
            throw "$suite timed out"
        }
        [IO.File]::WriteAllText((Join-Path $build "$suite.log"), $output.Result)
        [IO.File]::WriteAllText((Join-Path $build "$suite-errors.log"), $errors.Result)
        $checks = @($output.Result -split '\r?\n' | Where-Object { $_ -match '^PASS ' }).Count
        Write-Output "$suite exit=$($process.ExitCode) passed=$checks"
        if ($process.ExitCode) {
            $failures++
            $output.Result -split '\r?\n' | Where-Object { $_ -match '^FAIL ' } | Write-Output
        }
    }
    if ($failures) { throw "$failures test suites failed. See $build for logs." }
} finally {
    Pop-Location
}
