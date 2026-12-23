# Security

Please report security problems privately, not in a public issue: on the repository's
[Security tab](https://github.com/ahmad-luqman/AIGameEngine/security), choose **Report a vulnerability**. Say what an
attacker needs, what they gain, and how to reproduce it. Suevite is maintained by one person, so there is no guaranteed
response time. You will be credited in the changelog unless you prefer not to be.

Only the newest release gets fixes.

## What counts

- A project, asset, archive, save file or network packet that makes Suevite or an exported game run code, write outside
  the project and its saved data, or corrupt memory. All of these are treated as untrusted, and nearly all of their formats
  are fuzzed (`Tests/Fuzz`).
- A Lua script that runs native code or other programs, or reads or changes data outside the project and its saved data.
  (It may name an image, a model or a sound outside the project, which the engine then loads, but cannot read what is in it.)
- A web page, or another user of the computer, that can run commands in the editor's automation server.

## What does not

- Programs on your own computer using the automation server. It listens only on this computer and wants an
  access token, but the token is in a file that every program you run yourself can read ([MCP.md](Docs/MCP.md)). Start the
  editor with `--no-server` to turn the server off.
- Another user of the computer keeping the server's only connection busy. Without the token they can block it, not use it.
- A Lua script in an exported game that never returns, and so freezes that game. The editor and the CLI stop such scripts.
- Cheating in multiplayer games beyond what [Networking.md](Docs/Networking.md) says the host checks.
- A file that only makes Suevite stop with an error or use a lot of memory. Report those as ordinary bugs.
