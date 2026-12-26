# Build and test on Windows

AI File Exchange 0.2.3 is based on the validated File Exchange Desktop 0.2.3
implementation.

## Requirements

- Windows, 64-bit.
- Qt 6.10.2, with the MinGW 64-bit desktop kit (Qt Core, GUI and Widgets).
- MinGW 13.1.0, CMake 3.21 or later and a CMake-compatible build tool.
- Python 3 for the offline regression tests; no additional Python packages
  are required by those tests.
- OpenAI's separate tunnel client for a live connection (see [InstallationPrompt.txt](InstallationPrompt.txt)).

Install these dependencies from their official sources. If using Qt Creator,
open `CMakeLists.txt`, select the Qt 6.10.2 MinGW 64-bit kit, configure and
build the project. The executables will be in the selected build directory's
`bin` subdirectory.

Alternatively, in PowerShell, from the source directory, adjust these examples
to the actual installation paths:

```powershell
$qt = 'C:\Qt\6.10.2\mingw_64'
$compiler = 'C:\Qt\Tools\mingw1310_64\bin'
$env:Path = "$qt\bin;$compiler;$env:Path"
cmake -S . -B build -G "MinGW Makefiles" "-DCMAKE_PREFIX_PATH=$qt" -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
$bin = (Resolve-Path .\build\bin).Path
py -3 -E .\check_suite.py $bin
```

The suite runs nine Windows-only offline checks covering the session helper,
MCP stdio, file operations, access boundaries, revocation and recovery. It
uses disposable fixtures and does not require a live tunnel.

## Local portable package

The included `package_windows.ps1` is the existing development-packaging
script. To create a package for local testing, obtain a compatible Windows
build of `tunnel-client.exe` from the official upstream project and copy it
beside FileExchangeControl.exe. Then run, adjusting the paths as needed:

```powershell
.\package_windows.ps1 -BinDirectory $bin -OutputDirectory .\portable -Configuration Release -QtBin "$qt\bin" -CompilerBin $compiler
py -3 -E .\check_portable.py .\portable
```

Use a new output directory. The script invokes `windeployqt`, copies the
executables and runtime dependencies, and generates `SHA256SUMS.txt`.
The optional software OpenGL rasterizer and Direct3D shader compiler are
excluded because this is a Qt Widgets application. The second command
verifies the package and runs the offline checks without Qt on PATH.

If the verified local script is blocked by your PowerShell execution policy,
you may run it in a separate process with a process-only policy exception
rather than altering your normal policy. Do not use this exception for
untrusted scripts. After packaging, launch the portable control application
on Windows and verify that its title is AI File Exchange and that the
Settings, Session, Access and file-dialog controls display correctly.
The offline checks do not exercise the graphical interface.

This development script does not assemble all necessary third-party
redistribution materials. Before distributing a binary package publicly,
identify every bundled component and version, include the applicable licenses
and notices, satisfy all relevant source/relinking obligations, and verify
the final manifest and build on a clean Windows machine. Do not upload a
development working directory or any local configuration.
