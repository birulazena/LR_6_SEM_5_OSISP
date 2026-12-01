$exe = ".\reg_backup.exe"
$passed = 0
$failed = 0

function Check-Exit($name, $actual, $expectedZero) {
    if (($expectedZero -and $actual -eq 0) -or (-not $expectedZero -and $actual -ne 0)) {
        Write-Host "[PASS] $name" -ForegroundColor Green
        $script:passed++
    } else {
        Write-Host "[FAIL] $name (exit=$actual)" -ForegroundColor Red
        $script:failed++
    }
}

& $exe --mode generate --run-id test --seed 2552 --count 20 --log data/test.log | Out-Null
$rc1 = $LASTEXITCODE
& $exe --mode export --run-id test --file data/tmp_test.json --log data/test.log | Out-Null
$rc2 = $LASTEXITCODE
& $exe --mode import --run-id test --file data/tmp_test.json --log data/test.log | Out-Null
$rc3 = $LASTEXITCODE
& $exe --mode verify --run-id test --log data/test.log | Out-Null
$rc4 = $LASTEXITCODE
Check-Exit "Full cycle generate->export->import->verify" ($rc1 + $rc2 + $rc3 + $rc4) $true

& $exe --mode export --run-id test --src NonExistentBranch --file data/tmp_bad.json --log data/test.log 2>&1 | Out-Null
Check-Exit "Error on missing source branch" $LASTEXITCODE $false

Set-Content -Path "data/tmp_corrupt.json" -Value "{ broken json"
& $exe --mode import --run-id test --file data/tmp_corrupt.json --log data/test.log 2>&1 | Out-Null
Check-Exit "Error on corrupted JSON" $LASTEXITCODE $false

& $exe --mode export --run-id test --src "..\OutsideBranch" --file data/tmp_bad.json --log data/test.log 2>&1 | Out-Null
Check-Exit "Block unsafe path outside study branch" $LASTEXITCODE $false

& $exe --mode generate --run-id test --src Restored --seed 9999 --count 20 --log data/test.log | Out-Null
& $exe --mode verify --run-id test --log data/test.log 2>&1 | Out-Null
Check-Exit "Detect mismatch between different branches" $LASTEXITCODE $false

& $exe --mode clean --run-id test --log data/test.log | Out-Null
Check-Exit "Clean study branch" $LASTEXITCODE $true

Remove-Item -ErrorAction SilentlyContinue data/tmp_test.json, data/tmp_corrupt.json, data/tmp_bad.json, data/test.log

Write-Host "`nSummary: PASSED=$passed FAILED=$failed"
if ($failed -gt 0) { exit 1 }