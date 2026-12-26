# Tools and tests

- [Building](#building)
- [Building offline](#building-offline)
- [Running the tests](#running-the-tests)
- [What each test covers](#what-each-test-covers)
- [Sanitizers](#sanitizers)
- [Tools](#tools)

## Building

```sh
cmake -S . -B build && cmake --build build -j 8
```

| Needed for | What |
| --- | --- |
| The servers | CMake 3.22, a C++20 compiler, OpenSSL 3 with its headers. Boost is in `third_party/boost` |
| The tests | GoogleTest and Python 3. Without them, their tests are left out |
| The Unity client's tests | .NET 8. Likewise |
| The monitor's page | Node.js 22.18 or newer |

## Building offline

The servers, the offline plugin and the C++ tests need nothing from the internet. Have these installed before you disconnect; on
Ubuntu or Debian:

```sh
sudo apt install cmake build-essential libssl-dev         # needed
sudo apt install libgtest-dev python3 openssl             # for the tests
```

Three things do load something, and each can be left out:

| What | Without a network |
| --- | --- |
| The monitor's page | Build it once where there is one (`cd monitor && npm install && npm run build`), and copy the folder `monitor/dist` along. It is not in version control. Without it the servers run as usual, and the monitor says that its page is missing |
| The Unity client's tests | They load Newtonsoft.Json. Copy the folder `~/.nuget/packages` from a machine that has run them, or leave them out: `ctest --test-dir build -E unity_client` |
| The Unity package itself | Unity loads Newtonsoft.Json for it, from its own registry or its cache |

**Boost** comes with the source: version 1.83.0, only the parts that are used, with one security fix. Where it is from and how to replace it is in
`third_party/boost/README.md`. To use the one that is installed on your system, 1.75 or newer, add `-DWICKFALL_SYSTEM_BOOST=ON`. Your
system keeps that one up to date; the included one has to be updated by hand.

## Running the tests

```sh
ctest --test-dir build -j 5 --output-on-failure      # everything
ctest --test-dir build -R reconnect                  # one, by name
./build/wickfall_tests --gtest_filter='Combat.*'     # some of the unit tests
python3 tests/e2e.py build/wickfall_coordinator build/wickfall_matchserver recovery
```

`-j` runs tests side by side; each uses free ports of its own. The end-to-end tests depend on real time, so
do not use more than the machine can handle.

## What each test covers

| Test | Checks |
| --- | --- |
| `unit` | Rules, battles, matchmaking, storage and other parts by themselves (`tests/*_test.cpp`) |
| `protocol_names` | Message names and version agree between server, Unity package and protocol guide |
| `docs` | These guides: links, options, error codes, examples, all heroes and items, and that no source file is left out |
| `unity_client_build` | The package's code compiles the way Unity 2021.3 would do it |
| `e2e_unity_client` | The package plays a match against real servers, including lost connections |
| `e2e_unity_client_3g` | The same through a network that stalls, breaks and vanishes at random. Checks that every action counts once and no result is missed. Prints its seed; repeat one with `WICKFALL_SEED`. Odd ones are encrypted |
| `e2e_unity_client_service` | What players notice of operators: updates, notices, maintenance, reports, bans; and of wrong certificates |
| `unity_client_offline` | The package plays with the native plugin; playback stays in step. Its replay shows the same as the match did, from every seat and moment; damaged files are refused |
| `monitor_page` | The monitor's page: types, numbers, axes, weak points, places on the map |

The other `e2e_…` tests are scenarios in `tests/e2e.py`. They start real servers and connect real clients:

| Scenario | Story |
| --- | --- |
| `lobby` | Three friends play one private match and are rated for it |
| `party` | A party queues as one, plays together, moves into lobbies, and passes on its lead |
| `session` | A lost connection keeps party and lobby for a while |
| `weak_signal` | Lost answers, repeats and stragglers, as on a mobile network. Nothing counts twice |
| `items` | Loot rounds, choosing an item and wearing it |
| `monitor` | The monitor tells the truth about servers, matches and trouble, only to those who have the key |
| `replays` | A finished match can be watched again, shows what its players saw, and only to them |
| `encryption` | Everything is encrypted, plain text is refused, and nobody can pose as a server |
| `operators` | Bans, names, notices, maintenance, stopping matches and servers; only with the right key. Metrics |
| `backups` | A copy is enough to go on after the file is lost |
| `same_name` | A second match server with the name of a running one is turned away and harms nobody |
| `workflow` | The whole path of a ranked match, in order, for eight Steam players |
| `recovery` | The coordinator dies in the middle of a match; the result still counts, once |
| `server_loss` | A match server dies: its players are released and keep their rating |
| `drain` | A server told to stop finishes its match, takes no new ones, then exits |
| `many_matches` | Twelve matches at once on four workers |
| `spectators` | Others watch, and learn no secrets by it |
| `battle_streaming` | Battles are told in time, the same to everyone, and never give away the end |
| `reconnect` | What was missed is told again, once, even after the match has ended |
| `state_updates` | A request is answered with what it changed, and nothing else |
| `hostile` | Bad tickets, bad logins, malformed and oversized input, floods, impostors |
| `steam` | Steam decides who gets in, slowness there holds up nobody else, and the key stays private |

A new scenario is a function in `tests/e2e.py`. Add its name to `SCENARIOS` there and to the list in
`CMakeLists.txt`.

## Sanitizers

Use them after changing anything that involves threads, memory or connections. Each needs a build of its
own:

```sh
cmake -S . -B build-asan -DWICKFALL_SANITIZE=address,undefined && cmake --build build-asan -j 8
ctest --test-dir build-asan -j 5 --output-on-failure

cmake -S . -B build-tsan -DWICKFALL_SANITIZE=thread && cmake --build build-tsan -j 8
setarch "$(uname -m)" -R ctest --test-dir build-tsan -j 5 --output-on-failure
```

`setarch -R` turns off random addresses, which the thread checker cannot cope with on some newer kernels.
`unity_client_offline` is left out of these builds, because .NET cannot load a library built this way.

With GCC these builds print many warnings (`-Wtsan`, `-Wstringop-overflow`) about Boost's and the system's
own headers. They can be ignored; a normal build prints none.

## Tools

| Program | Source | What it does |
| --- | --- | --- |
| `./build/wickfall_sim 500 [seed]` | `src/sim_main.cpp` | Plays matches between bots. Shows how long they last, and how often each trait and loot round is won |
| `./build/wickfall_sim heroes [battles]` | | How often each hero wins in fair random battles. Use it for [balancing](modules/match-server/content.md#balancing) |
| `./build/wickfall_sim items [battles]` | | The same for items, each against others of its tier |
| `./build/wickfall_bench` | `src/bench_main.cpp` | CPU time of a battle, a message, a whole match. Use it on an idle machine |
| `python3 tests/load.py build 300 20` | `tests/load.py`, `src/load_main.cpp` | A real server with 300 matches of eight connected players at 20 times the normal speed. Shows CPU, memory, and how long requests take |

What `load.py` prints:

| Value | Look for |
| --- | --- |
| Answered in … (99%) | More than a few milliseconds: the server is overloaded |
| Network thread | Near 100%: this process is full. Start another one |
| Workers | Near the number of cores: raise `--workers`, or use more machines |

Add `encrypted` after the speed to see what encryption costs. Everything runs on one machine, so leave a margin when planning. Options for the
match server can be added at the end, for example `--battle-chunk-ms 0`.
