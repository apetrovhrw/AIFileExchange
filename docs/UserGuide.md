# AI File Exchange — User Guide

Version 0.2.3 · Windows 64-bit

AI File Exchange lets ChatGPT read selected files on your computer and, when you authorize it, create or replace files. You decide exactly what is accessible and when that access is active. The program is independently developed and is not affiliated with OpenAI.

## Why AI File Exchange?

**For programmers: keep your existing programming language, compiler, editor, IDE and build system.** AI File Exchange works independently of all of them. Whether you develop in C++, Python, Java, JavaScript, Fortran, or another language, you can exchange project files with ChatGPT without installing language-specific integrations, compiler extensions or IDE plugins. Your existing tools remain responsible for compiling, running and testing the project. Only the one-time AI File Exchange and ChatGPT connection setup is needed.

- **Universal file exchange.** The program transfers exact bytes, regardless of file format. It is useful not only for source code but also for documents, scientific data, engineering projects and other digital files. ChatGPT's ability to interpret or modify particular formats depends on its own capabilities; the file-size and platform limits still apply.
- **Security through limited authority.** You choose exactly which files and folders may be read or written. The program deliberately offers no arbitrary remote command execution, file deletion or general control of your computer. Access can be revoked at any time.
- **Transaction integrity.** SHA-256 verification, conditional replacement, transaction journaling and interrupted-write recovery help protect file integrity and avoid unintended overwrites.
- **Simplicity and minimal ongoing maintenance.** Once configured, you no longer need to repeatedly upload files, download replacements and copy them back into the correct directories. Start a session when needed, authorize the desired access, and revoke it when finished. Credentials and software compatibility may need occasional attention.
- **Free and open source.** There is no charge for AI File Exchange itself. Its own source code is available for use, modification and redistribution, subject to applicable third-party licenses. OpenAI subscription or service charges are separate.

## 1. First-time setup

If you have not installed and configured the program yet, use the separate `InstallationPrompt.txt` file. Open a new ChatGPT conversation, attach the file or copy its entire contents, and follow the assistant's instructions one step at a time. It will guide you through extracting the program, creating or selecting your tunnel and API key, setting a local password, connecting the private ChatGPT plugin, and testing the connection.

**ChatGPT subscription:** As of December 2026, ChatGPT Plus is the minimum individual subscription for our supported setup. AI File Exchange has been tested with ChatGPT Plus. You also need permission to use Secure MCP Tunnel and add a private custom MCP server in your ChatGPT account or workspace. These capabilities depend on your account and OpenAI's current policies; verify availability before changing your subscription. Installing AI File Exchange does not provision the OpenAI service. See https://chatgpt.com/pricing/ and https://help.openai.com/en/articles/12584461-connecting-custom-mcp-servers-in-chatgpt for current information.

The remainder of this guide assumes first-time setup succeeded.

## 2. The control window

Open `FileExchangeControl.exe`. The window is titled **AI File Exchange**. It has three sections:

| Section | What it does |
|---|---|
| **Settings** | Shows the selected working folder and tunnel profile. These are normally established during first-time setup. |
| **Session** | Starts or stops the live tunnel session. Opening the control window alone does not start the tunnel. The local password confirms that you intend to start a session. |
| **Access** | Contains separate lists of files and folders ChatGPT is allowed to read or write. You activate or revoke these permissions. |

Use one control application instance at a time. Switching working folders or profiles changes the local setup, so do not do it casually during normal use.

## 3. Start a working session

1. With the AI File Exchange control window already open, check the working folder and tunnel profile.
2. Click **Start tunnel**. Enter your tunnel runtime API key if prompted, then your local password. Never send either secret to ChatGPT.
3. Wait for the local session helper to become active. In a ChatGPT conversation with your private AI File Exchange plugin selected, ask ChatGPT to verify the connection using `server_info` or `echo`. The local session helper status alone is not proof that the remote connection is working.
4. Check the **Files/folders for reading** and **Files/folders for writing** lists. The access permissions are not active on a fresh session until you enable them.
5. Click **Enable listed access** when you are ready. Check the status message to confirm whether reading, writing or both are enabled.

If you simply want ChatGPT to inspect a file, authorize reading only: remove any unnecessary entries from both lists, including the default Exchange-folder entry from the writing list. You can add writing permissions later when you actually need to make changes.

## 4. Choose what ChatGPT can access

The left-hand list controls reading and the right-hand list controls writing. They are independent: adding a file to one list does not add it to the other.

| Button | Effect |
|---|---|
| **Add file path…** | Add one specific file path. In the writing list you can also specify a new file that does not yet exist, provided its parent folder exists. |
| **Add folder…** | Add an existing local folder and, ordinarily, its existing subfolders. |
| **Remove** | Remove selected entries from that list. It does not delete files from your computer. |
| **Enable listed access** | Activate the current read and write lists during a running session. |
| **Revoke access** | Deactivate both lists without forgetting their saved selections. |

A file or folder grant remains local to your selected working folder's saved setup. Adding or removing entries while access is active updates the active grants; for important projects, revoke access before making substantial changes to the lists and reviewing them before re-enabling access.

### Your first exchange: the default Exchange folder

The `Exchange` subfolder inside the working directory is a convenient place for small exchanges and temporary test files. When you select a working folder for the first time, **Exchange folder** is preselected in both the reading and writing lists. This is only a selection: no actual file access is granted until you start the tunnel, review the lists and click **Enable listed access**.

To try it immediately, keep only disposable files in Exchange, enable access, and ask ChatGPT: “Create a new file named hello-from-chatgpt.txt in the Exchange folder with a short greeting.” Open the resulting file on your computer. You can also put a small text file in Exchange and ask ChatGPT to read it. Revoke access and stop the tunnel afterwards.

You can remove the Exchange folder from either list or both with **Remove**. Your choices are remembered. Removing an entry does not delete the folder itself; the Exchange subfolder must remain present for the selected working directory to be valid.

A grant for this special folder covers ordinary files immediately inside it, not its subfolders. Other authorized local project folders can be shared recursively. New files inside an authorized folder can become accessible too, so review its contents carefully.

### Example: ask ChatGPT to review a file

1. Revoke any current access. Remove unnecessary entries, including Exchange if not needed; add only the desired file to the reading list and leave the writing list empty.
2. Enable access.
3. Ask ChatGPT: “Please locate the shared file and review its contents. Do not change it.”

### Example: collaborate on a project file

1. Back up the original file, ideally in a version-controlled project, and revoke any current access.
2. Remove unrelated entries and add that file to both the read and write lists.
3. Enable access and ask ChatGPT to read it, propose a specific change and apply it only when you approve.
4. Review the resulting file or Git diff yourself before using or committing the changes.

### Example: collaborate on a project folder

Suppose you have an existing project with several source files and subfolders. You can collaborate with ChatGPT directly on that folder without copying individual files into Exchange.

1. Back up the project or make a clean Git commit. Check the scope of the intended folder for credentials, private data, repository metadata and unrelated files. Prefer a source-only subfolder if the project root contains sensitive material.
2. Revoke any existing access. Remove unrelated entries and use **Add folder…** in the reading list to select the project folder. Leave the writing list empty while ChatGPT is only analyzing the code.
3. Enable reading and ask ChatGPT: “Review the shared project folder and its subfolders. Identify the changes needed to fix this issue, but do not modify anything yet.”
4. If you approve the proposed change, revoke access, add the same folder to the writing list (or add only the particular files that need editing), and enable the reviewed lists again. Ask ChatGPT to apply the agreed changes. Authorized existing subfolders are accessible recursively; no separate permission for each individual file is needed.
5. Review the Git diff or changed files, then build and test in your usual editor, IDE, compiler or other development environment. Revoke access when finished.

### Example: receive a new file

With access revoked, add a new filename in an existing folder to the writing list, or authorize the appropriate dedicated folder for writing. Review and enable access, then ask ChatGPT to create that file. Check the result yourself. AI File Exchange prevents its creation operation from overwriting an existing file.

## 5. What the program can and cannot do

- ChatGPT can list authorized readable files, inspect their size and SHA-256 checksum, and read exactly the bytes of authorized files.
- ChatGPT can create authorized new files and conditionally replace authorized existing files. Conditional replacement checks the previous SHA-256 checksum to help prevent accidentally overwriting intervening changes. Give reading permission too when ChatGPT needs to inspect an existing file before replacement.
- Files transferred by this version are limited to 1 MiB each.
- The destination's parent folder must already exist. AI File Exchange does not offer directory creation, file deletion, or arbitrary command execution as MCP operations.
- The server reports tool-specific file identifiers for external files and folders. Let ChatGPT inspect those using the plugin rather than guessing names. For a new file in an authorized external write folder, the server reports the appropriate folder identifier.
- File Exchange is a tool for a trusted, single-user environment. It is not a hardened sandbox against other software running under your Windows user account.

## 6. Finish a session

1. Click **Revoke access** when you no longer need ChatGPT to read or write your files.
2. Make sure the status indicates that access has been revoked.
3. Click **Stop tunnel** when you have finished working.
4. Close AI File Exchange if you wish. Your saved lists and local configuration can be reused for later sessions.

For the next session, you will normally start the existing tunnel and enter your credentials again as prompted. You do not create a new tunnel or set a new local password each time.

## 7. Troubleshooting

| What you observe | What to check |
|---|---|
| **Start tunnel** is unavailable | Select the prepared working folder; confirm that it contains FileExchangeServer.exe, Exchange and Logs, that the local password has been set, and that a tunnel profile is entered. Check that tunnel-client.exe is beside the control executable. |
| Tunnel start or plugin discovery fails | Check the runtime API key permissions, tunnel identity, Platform organization and ChatGPT workspace association, and whether the local tunnel is actually running. Follow the current official Secure MCP Tunnel instructions. |
| ChatGPT cannot read a file | Check that the correct private plugin is selected, the path is on the reading list, access is enabled and the file is a supported ordinary file within the size limit. |
| ChatGPT cannot write a file | Check the writing list, active permissions, filename, existing parent folder and size limit. For replacing a file, the previous checksum must still match; do not force a replacement over unexpected changes. |
| The remote connection is active, but the window reports access revoked | This is an intended safe condition. Enable the reviewed access lists only when you actually need them. |

Never send an API key or password in a support request or a screenshot. If you need assistance, start a ChatGPT conversation and describe the actual status or error message, omitting sensitive information. The official Secure MCP Tunnel documentation is at https://developers.openai.com/api/docs/guides/secure-mcp-tunnels.

## 8. Keep your files safe

- Grant only the smallest set of files or folders necessary. Avoid sharing your whole home directory, entire drives or directories containing keys, passwords, confidential records or unrelated repositories.
- Back up important files and review any proposed or actual changes. A write grant permits file modification within its scope; use it only when intended.
- Do not share the working directory itself as a broad grant merely because it holds the application. It can contain local password-verifier data, grant files, logs and other private state. The saved tunnel profile and local runtime data must never be published.
- Use a strong unique local password and a properly scoped runtime key. Keep the key in a trusted password manager and enter it privately when prompted.
- Revoke access and stop the tunnel when you are finished. Do not leave the session open unintentionally.

AI File Exchange is provided as is, without warranty or a commitment to technical support, bug fixes or future development. Use it at your own risk. Feedback is welcome but entirely optional.
