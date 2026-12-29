# Contributing

Issues and pull requests are welcome. For a security problem, please read [SECURITY.md](SECURITY.md) first.

## Before you send a change

With the libraries built and `LIBRARY_PATH` set as the [README](README.md#build-it) says:

```sh
blood check
blood lint
blood test
```

Nothing runs the tests for you, as there is no CI here. `blood check` has to pass, and all tests. `blood lint`
has much advice on code that is there already; please don't add new kinds of it. If a change touches Ethereum's rules,
please also run the official tests that it is about, as [docs/TESTS.md](docs/TESTS.md) says, and write in the
pull request which ones you ran and how many passed.

Run only one `blood` command at a time in a folder.

## Rules

- A change to Ethereum's rules names the EIP, or the part of the
  [consensus specs](https://github.com/ethereum/consensus-specs) that it follows.
- Input can be hostile. A bad block or message has to give an error, and may never stop the program. Compare a
  number from outside with something before you add to it, since a sum that doesn't fit stops a program in Blood.
- Whatever others can send has a limit, for each of them and for all together. The limits are in
  [docs/DESIGN.md](docs/DESIGN.md#what-others-can-take-and-where-it-ends).
- Most packages have no socket, no clock and no random numbers of their own, so tests can give them any. Please
  keep it so: `caps` in a `package.blood` says what a package may do.
- Don't copy code from other clients. Ideas are fine, with credit in [docs/CLIENTS.md](docs/CLIENTS.md).
  Anything else that comes from elsewhere goes into [THIRD_PARTY.md](THIRD_PARTY.md), with its license.
- No new code in C, and no new library, without an issue about it first.
- If a number in the README or in `docs` changes, measure it again and say how.
- Short comments in plain words. They say why, and what a caller has to know.

## Commits and pull requests

- One change per pull request. Start a commit's subject with the part that it changes, such as
  `fork_choice: skip blocks that conflict with the final one`.
- A bug fix comes with a test that fails without it.
- No machine names, addresses, keys or paths of your own in code, tests, docs or commit messages.
- Coding agents are welcome. You answer for what you send, so read it first, and only report tests that were
  really run.

By sending a change, you agree that it is under the [GNU General Public License, version 3](LICENSE), like the
rest.
