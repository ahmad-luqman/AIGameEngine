# What may break, and when

Suevite is early alpha. Versions are `0.<minor>.<patch>` until 1.0, and the numbers mean:

- **Patch** (0.1.0 to 0.1.1): fixes. Your project, scripts and tools keep working.
- **Minor** (0.1 to 0.2): anything below may change. The [changelog](../CHANGELOG.md) lists each such change under
  **Breaking**, with what to do about it.

A bug fix may change behaviour that a game relied on in any version. The changelog says so when that is likely.

| What | Until 1.0 |
|------|-----------|
| Project files (scenes, prefabs, materials, settings) | A minor version opens the files of the one before it, or the changelog says how to convert them. The other way round is not supported: scenes, prefabs, materials, input actions and saved games with a newer format are refused, but project settings and animation files carry no format version, so an older Suevite may ignore what it does not know. Keep projects in version control, and commit before you upgrade. |
| Lua API and components | Names and behaviour may change in a minor version. |
| Automation commands (CLI, MCP) | The same. `suevite help` always describes the version you run. |
| Physics results | The same inputs give the same results on every platform within one version, not across versions. Recorded replays may stop matching after any upgrade. |
| Network protocol | Host and clients need the same game built with the same Suevite version. |
| Exported games | They contain their engine, so upgrades never touch them. |
| Saved games (`Storage`) | Files of an earlier minor version load, as for project files. |
| C++ API of the engine | No promise: it exists for the editor, the runtime and the CLI. |

From 1.0 on, only a new major version may break the first three rows.
