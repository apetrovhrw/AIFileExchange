# AI File Exchange

AI File Exchange is a Windows desktop utility for collaborating with ChatGPT or
another compatible OpenAI MCP client on files stored on your computer.
It provides a graphical control panel for a local Model Context Protocol (MCP)
server connected through OpenAI's Secure MCP Tunnel.

AI File Exchange is independently developed and is not affiliated with,
endorsed by or sponsored by OpenAI.

You choose the files and folders that the client may read or write, enable
that access for the session, and revoke it when you no longer need it.

## Work with ChatGPT without changing your development environment

**Use any programming language, compiler, editor, IDE or build system.**
No language-specific integrations, compiler extensions or IDE plugins are
required. The one-time AI File Exchange and ChatGPT connection setup is
independent of your development tools.

- **Universal file exchange:** work with source code, documents, data and
  other files; transfers preserve exact bytes.
- **Limited authority:** you choose readable and writable files and folders,
  and can revoke access.
- **Transaction integrity:** SHA-256 checks, conditional replacement and
  recovery help protect file integrity.
- **Simple ongoing use:** exchange files without repeated manual uploads and
  downloads.
- **Free and open source:** use, modify and redistribute the program itself,
  subject to third-party licenses.

## Download and get started

Download `AIFileExchangePortable_0.2.3.zip` from this repository's Releases
page and verify its SHA-256 using the release checksums. Extract it into a
dedicated folder. No compiler, Qt installation or Python is required to use
the portable program.

1. Open [InstallationPrompt.txt](docs/InstallationPrompt.txt) and attach or
   paste its entire contents into a new ChatGPT conversation. Follow the
   guided one-time setup, including the connection and first file exchange.
2. Read the [User Guide](docs/UserGuide.md) for everyday use. An offline HTML
   version and the installation prompt are also included in the portable ZIP.

**Account requirements:** As of December 2026, the supported individual
setup requires ChatGPT Plus or higher, and access to Secure MCP Tunnel and
private custom MCP servers. Account/workspace eligibility can change;
verify availability before changing your subscription. OpenAI service charges
are separate from this free program.

**Third-party software:** The portable package dynamically links Qt 6.10.2
under LGPLv3 for the deployed libraries and plugins and includes other
separately licensed dependencies. See [Third-party notices](THIRD_PARTY_NOTICES.md).
The accompanying release asset `AIFileExchange_0.2.3_ThirdPartySources.zip`
contains Qt and compiler-runtime source materials; ordinary users need only
the portable ZIP.

## Features

- Separate lists of file and folder grants for reading and writing.
- Recursive sharing of explicitly selected project folders, including new
  files in their existing subfolders.
- Exact byte transfer with SHA-256 verification, creation without overwriting,
  and conditional replacement using the expected previous SHA-256.
- Local password verification before starting a tunnel session.
- Transaction journaling and startup recovery for file writes.
- Revocable access; a new server session starts with file access disabled.

AI File Exchange does not offer arbitrary command execution or file deletion as
MCP tools. Files transferred by this version are limited to 1 MiB each.
The destination directory must already exist to create a file.

## Build from source

This version is designed for 64-bit Windows and was developed with Qt 6.10.2
and MinGW 13.1.0. It consists of three executables:

- `FileExchangeControl.exe`: the desktop control panel.
- `FileExchangeSession.exe`: local password verification and session helper.
- `FileExchangeServer.exe`: the local MCP server.

The separate OpenAI `tunnel-client.exe` is needed for remote MCP access.
It requires a compatible Secure MCP Tunnel configuration and a runtime API
key. Access to the relevant OpenAI service depends on your account and
organization; installing AI File Exchange alone does not provision that service.

See [Build and test](docs/BUILD.md) and the [User Guide](docs/UserGuide.md)
for the steps. See [Third-party notices](THIRD_PARTY_NOTICES.md) for
dependencies and their separate licenses.

## A note from the developer

AI File Exchange was originally developed to facilitate my own collaboration with
ChatGPT. Having found it useful in practice, I decided to make it freely
available to anyone who might benefit from it.

I have no commercial ambitions for this program. You are welcome to use,
modify, incorporate or redistribute it, in whole or in part, for any purpose,
subject to the applicable third-party licenses.

The program is provided as is, without warranty or any commitment to technical
support, bug fixes or future development. Its use is at your own risk.

My only request — entirely optional — is that you share your feedback and
experience with the program.

I hope you find AI File Exchange useful.

## License

See [LICENSE](LICENSE) for the license of AI File Exchange's own source code.
Third-party components retain their own licenses.
