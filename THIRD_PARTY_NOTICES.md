# Third-party notices

AI File Exchange's own source code is covered by LICENSE. This source-only
distribution does not include the source or binaries of the dependencies
listed below. Their licenses are separate from AI File Exchange's license.

| Component | Role / applicable upstream licensing |
|---|---|
| Qt 6.10.2 (Core, GUI and Widgets; platform and other deployed plugins if used) | Application framework. Qt offers commercial and open-source licensing; these modules are available under LGPLv3. See the exact installed Qt license materials and [Qt 6.10 licensing](https://doc.qt.io/qt-6.10/licensing.html). Qt includes third-party code with additional notices. |
| MinGW-w64 / GCC 13.1.0 runtime | Build toolchain; a portable binary deployment may include GCC and MinGW-w64 runtime libraries. GCC runtime libraries have component-specific terms including the [GCC Runtime Library Exception](https://gcc.gnu.org/onlinedocs/libstdc++/manual/license.html). Check the installed runtime packages and their exact licenses. |
| OpenAI Secure MCP Tunnel client | Separate process, distributed upstream under the [Apache License 2.0](https://github.com/openai/tunnel-client/blob/master/LICENSE). If redistributed, preserve the license, required NOTICE and dependency notices for the exact release. |
| Windows APIs, including BCrypt | Operating-system functions used at run time; no Windows system DLLs are bundled in this source distribution. |
| Python 3 | Interpreter for the standard-library-only test scripts; not a runtime dependency of the three AI File Exchange executables. |

## Release downloads

The Windows portable ZIP supplied with release 0.2.3 contains the applicable
license texts, dependency notices, component inventories and instructions
for replacing the dynamically linked Qt libraries. Download the companion
`AIFileExchange_0.2.3_ThirdPartySources.zip` from the same release for the
Qt source archives and compiler-runtime source/build materials. The portable
ZIP and the source materials are separate release assets.

## Binary redistribution

Any separately distributed Windows binary package must be audited against
its actual file manifest, including Qt plugins and compiler runtime files.
For Qt, follow the selected license terms and include the required notices
and corresponding source/relinking arrangements. For the tunnel client,
retain the full upstream license and NOTICE for the particular release and
any required third-party materials. Verify any additional files such as
companion executables separately. The source-only notice above is not by
itself a complete license bundle for binaries.

Official references:

- [Qt open-source license obligations](https://www.qt.io/development/open-source-lgpl-obligations)
- [Qt licensing](https://doc.qt.io/qt-6.10/licensing.html)
- [GCC runtime licensing](https://gcc.gnu.org/onlinedocs/libstdc++/manual/license.html)
- [MinGW-w64](https://www.mingw-w64.org/)
- [OpenAI tunnel-client repository](https://github.com/openai/tunnel-client)
