# Run from Windows with Python 3.11. Only the build computer needs Python.
$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '..')
try {
    $python = 'build/installer-env/Scripts/python.exe'
    if (!(Test-Path $python)) {
        py -3.11 -m venv build/installer-env
        if ($LASTEXITCODE) { throw 'Could not create installer environment' }
    }
    & $python -m pip install pyinstaller==6.22.3 pillow==13.0.0 soundfile==0.14.0 pyxdelta==0.3.0 ndspy==4.2.0
    if ($LASTEXITCODE) { throw 'Could not install packaging dependencies' }
    & $python -m PyInstaller --noconfirm --onefile --windowed --name MKDS-Mod-Installer --specpath build --distpath build --workpath build/installer-work tools/mod_installer.py
    if ($LASTEXITCODE) { throw 'Packaging failed' }
    $process = Start-Process -FilePath 'build/MKDS-Mod-Installer.exe' -ArgumentList '--self-test' -PassThru -WindowStyle Hidden -Wait
    if ($process.ExitCode) { throw 'Packaged installer self-test failed' }
    Compress-Archive -Path 'build/MKDS-Mod-Installer.exe','Custom Stuff/START HERE.txt' -DestinationPath 'build/MKDS-Mod-Installer-Windows.zip' -Force
} finally {
    Pop-Location
}
