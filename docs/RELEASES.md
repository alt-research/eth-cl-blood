# Releases

A release is a tag, `vVERSION`, with notes and one archive for x86-64 Linux:

| File | What it is |
|---|---|
| `eth-cl-blood-vVERSION-x86_64-linux.tar.gz` | `beacon` and `validator`, a short README, and the licenses |
| `SHA256SUMS` | The archive's SHA-256 hash |

All releases are for research. Nobody has audited them.

## What the programs need

- **Linux with glibc 2.28 or newer.** That is Debian 10, Ubuntu 20.04, RHEL 8 and whatever came later. They
  need nothing else from the system but the kernel. Alpine has another C library, so they don't run there.
- **A processor with AVX2** and what came with it (`x86-64-v3`): Intel since Haswell, AMD since Zen. That is what
  Blood builds for by default. `BLOOD_CPU=generic blood build …` makes programs for older ones, but that wasn't tried
  with this client.

There are no builds for other systems.

## Checking a release

The hash finds a broken download:

```sh
sha256sum -c SHA256SUMS
```

It comes from the same page as the archive, so it says nothing about who built it, and the archives aren't
signed. But anyone can build the same files, on x86-64 Linux:

```sh
git clone https://github.com/alt-research/eth-cl-blood && cd eth-cl-blood
git checkout vVERSION
tools/release.sh release
cat release/SHA256SUMS
```

That takes about five minutes on 32 threads, and 2 GB of disk while it runs. It needs Blood 0.0.25, clang, git, curl,
make, Perl, binutils and the usual tools of GNU. It takes the files of the commit and nothing else from the folder,
fetches the libraries in C with their hashes, and builds everything in a new folder.

The same commit gives the same archive, byte for byte, if the compilers are the same: the C code is compiled by
the clang of the machine, and Blood calls that clang, too. Releases are built with the clang 18.1.3 of Ubuntu
24.04. Another version gives other bytes. The notes of a release also have the hashes of the two programs.

## Why it isn't static

Blood can also build static programs, with the C library musl. Both programs worked like that at the first try,
and would run on any Linux. But musl gives large blocks of memory straight back to the system and asks for them again.
Applying 374 real blocks of Hoodi with 6 threads took 62 to 68 s in place of 50 to 52, three runs each in turns on
one machine, with a fifth less memory. Static programs of Blood also lie at a fixed place in memory, which makes
faults in C code easier to use.

So releases are linked against an old glibc instead, that of Debian 10, which `tools/get_sysroot.sh` fetches as files.
Nothing of it is installed or run. The programs then use the glibc of the system on which they run, and are as quick
as ones that were built on it.

## Making one

1. Set the version in `pkg/about/about.blood`. All other places take it from there.
2. Run all of [TESTS.md](TESTS.md), and write the new numbers there.
3. Merge that into `main`, and tag the merge: `git tag -a vVERSION -m "eth-cl-blood vVERSION"`.
4. In a fresh clone of the tag, run `tools/release.sh`. Do it again in another folder, and compare.
5. Unpack the archive somewhere else. Start both programs in a container of Debian 10, and let `beacon` follow a
   network.
6. Publish the tag with both files, and with notes that say what changed, what was tested, and what wasn't.
