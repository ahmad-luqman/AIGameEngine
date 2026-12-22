# Contributing

Bug reports, questions and changes are welcome. Suevite is maintained by one person, so answers can take a while.

## Reporting a bug

Open an [issue](https://github.com/ahmad-luqman/AIGameEngine/issues) with the Suevite version, your system and graphics
card, what you did, what you expected and what happened. A small project that shows the problem helps most, and so does the
crash report if there was one ([where they are](Docs/Shipping.md#crash-reports)). Report security problems
[privately](SECURITY.md) instead.

## Changing the code

1. For anything larger than a fix, open an issue first. [ROADMAP.md](ROADMAP.md) says what is in scope and what is not.
2. Read [AGENTS.md](AGENTS.md): the architecture, the code style and the testing rules. They hold for people and AI agents
   alike.
3. Fork, branch, and build with `scripts/build.sh`; the [README](README.md#build) lists what you need.
4. Add tests. A bug fix comes with a test that fails without it.
5. Run `scripts/format.sh` and `scripts/test.sh`. Both must pass.
6. Open a pull request against `main`. CI builds and tests it on Windows, macOS and Linux, and has to be green before a
   merge.

You may use AI tools. You are responsible for what you submit: understand it, and test it.

Only submit work you have the right to give. By contributing you agree that it is published under the
[MIT license](LICENSE). Code copied from elsewhere needs a compatible license and an entry in
`scripts/generate_notices.py`.
