# Builds the OrangeBus unit tests (ESP-IDF linux target, Unity + CMock) and
# runs them inside the espressif/idf:v6.0 Docker image. Docker Desktop must be
# running. Arguments go to the Unity fixture runner:
#
#   .\test\host_test\run_tests.ps1             run all tests
#   .\test\host_test\run_tests.ps1 -v          list every test as it runs
#   .\test\host_test\run_tests.ps1 -g cdc      run one group (-n <name> for one test)
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$image = 'espressif/idf:v6.0'
$quoted = ($args | ForEach-Object { "'" + ($_ -replace "'", "'\''") + "'" }) -join ' '

# The image's entrypoint activates ESP-IDF; the build log is only shown on failure.
$script = @"
set -e
cd /project/test/host_test
if ! idf.py build > build.log 2>&1; then
    grep -E 'error|Error|undefined reference' build.log | head -40
    echo 'Build failed, full log: test/host_test/build.log'
    exit 2
fi
./build/orangebus_host_test.elf $quoted
"@ -replace "`r", ''

docker run --rm -v "${repo}:/project" $image bash -c $script 2>&1 |
    Where-Object { $_ -notmatch '^(\* |Checking "python3"|Python 3|"python3" has|Activating ESP-IDF|Setting IDF_PATH|Done! You can|Go to the project|  idf.py build|\s*$)' }
exit $LASTEXITCODE
