# The show must go on

A video game can’t hold its whole world at once. It fetches what you’re about to see and hopes to be in time. Here that’s a theatre: an actor walks, and stagehands rush to get the scenery on before the audience notices.

![An actor in a top hat walks past a giant bottle and a skull, while missing scenery is marked with tape on the floor](docs/images/show.webp)

**Try it:** download [`stage/index.html`](stage/index.html) and open it. It’s one file and works offline.

Walk the actor yourself, or play the same 62-second show three ways:

| What to fetch next | Time with a gap on stage |
| --- | --- |
| Wait until something’s missing | 17.4 s |
| Whatever’s nearest | 2.6 s |
| Whatever’s coming up | 0.8 s |

Same stage, same stagehands. Only the thinking changed. You can give them a bigger back room or a faster trolley and see when it stops mattering. The scenery is twelve real 3D models at their real file sizes.

## Backstage

The other half is the part that does the fetching, written in C++20. It loads files on several threads without going over a memory limit, and this page plays back what it did.

![Bars showing when each file was waiting, being read and in use](docs/images/backstage.webp)

```sh
python scripts/serve_inspector.py
```

Open http://127.0.0.1:8443. You only need Python 3.10 to look.

- **It never goes over its limit.** Room is set aside before a file is read, and it isn’t free again until everyone has let go.
- **Old versions don’t slip through.** If a file changes while it’s loading, the old copy is thrown away.
- **Damaged files are refused.** Every file’s size and fingerprint are checked before it’s handed over.
- **You can cancel halfway,** or shut down with work still waiting, and nothing leaks.

To build it and run everything, you need CMake and a C++20 compiler. There’s nothing else to download.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/asset_lab experiment
```

<details>
<summary><b>Good to know</b></summary>

- The show is a simulation. It fetches one piece at a time at a steady speed, and real disks aren’t that tidy.
- The show and the C++ loader are separate. The show is about what to fetch, and the loader is about fetching it safely.
- The loader reads and checks files. It doesn’t draw them.
- The recorded times come from one computer that may have remembered the files, so they’re not a disk speed test.
- More: [how it’s built](docs/architecture.md), [how to run it](docs/runbook.md), [what goes wrong and how it’s handled](docs/failure-analysis.md), [where the models come from](data/README.md).

</details>

## Checking it

```sh
node --test stage/stage.test.js
python -m unittest discover -s tests
python scripts/verify_evidence.py
```

The show is written twice, once in JavaScript for the page and once in C++. All 156 combinations have to agree exactly. The loader’s own tests also run with memory checking turned on.

Code: [MIT](LICENSE). Models: CC0. Fonts: Limelight and Mulish, under the SIL Open Font License.
