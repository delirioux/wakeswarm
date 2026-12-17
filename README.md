# WakeSwarm

![WakeSwarm](assets/logo.png)

Play a chord and wake the swarm. A living synth for the M-VAVE FM-1 that plays along with you.

The swarm sleeps in the dark until you touch a key. Then its voices fly to your chord, each to the nearest note, and you see
them do it: every ring on the screen is a pitch that sounds. Loosen them, let them climb, and drop them back on the chord.

**This is a test build.** It holds the swarm, its picture, your keys and a readout of how hard the FM-1 works, nothing more.
What it plays along with, the beat, the bass and the memory, comes after: [docs/ROADMAP.md](docs/ROADMAP.md).
How to play it: [docs/CHEATSHEET.md](docs/CHEATSHEET.md).

## Build

Linux on x86-64, Python 3 with Pillow and fonttools:

```
sh tools/get_toolchain.sh
./build.sh
```

The package is `build/felucca.fwsc`, identity `FM-1_47925379`. The tests run on the computer:

```
cc -O1 -g -fsanitize=undefined,address tests/ws_test.c -lm -o ws_test && ./ws_test
```

## Licence

GPL-3.0-only. WakeSwarm stands on [Overfall FM](https://github.com/delirioux/overfall-fm) and
[Felucca](https://github.com/hugelton/Felucca): see [CREDITS.md](CREDITS.md) and [LICENSING.md](LICENSING.md). It comes with no
warranty. Not affiliated with M-VAVE.
