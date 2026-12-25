# WakeSwarm

<p align="center"><img src="assets/logo.png" alt="WakeSwarm"></p>

<p align="center"><b>Pre alpha release, under development</b></p>

**[Try it in your browser](https://delirioux.github.io/wakeswarm/dev/try/)** ·
**[Install it on your FM-1](https://delirioux.github.io/wakeswarm/dev/install/)** ·
[Cheat sheet](docs/CHEATSHEET.md) ·
[WakeSwarm button map basic](docs/button-map-basic.png)

Play a chord and wake the swarm. A living synth for the M-VAVE FM-1 that plays along with you.

The swarm sleeps in the dark until you touch a key. Then its voices fly to your chord, each to the nearest note, and you see
them do it: every ring on the screen is a pitch that sounds. Leave it alone and it slowly falls asleep again.

**This is a test build**: the swarm, its picture and your keys, with a readout of how hard the FM-1 works. The beat, the bass and
its memory of what you played come next: [docs/ROADMAP.md](docs/ROADMAP.md).

## Try it

[The browser version](https://delirioux.github.io/wakeswarm/dev/try/) runs the firmware's own sound and picture. Turn your sound
on and play a chord with the mouse, by touch or with Z to / on your keyboard. It shows more pictures a second than the FM-1 does.

## Install it

1. Connect the FM-1 to a computer with a USB data cable.
2. Open [the installer](https://delirioux.github.io/wakeswarm/dev/install/) in Chrome or Edge.
3. Press Install and allow MIDI when the browser asks. Leave the cable in until it is done.

The same page takes you back to M-VAVE's official firmware. If WakeSwarm misbehaves, hold OCT- and OCT+ for five seconds: that
is the update mode, and the installer works from there.

## What it does now

- **Play**: the swarm flies to your chord. A single note brings its fifth.
- **Hold REC**: it tears loose and climbs. Let go and it drops on your chord.
- **Press PLAY**: it goes to sleep. Any key wakes it.
- **Sounds**: PRESETS picks the swarm's, ALGORITHM your own notes'. All of them are
  [Overfall](https://github.com/delirioux/overfall)'s synths.
- **Four knobs**: swarm (how loud), wild (how much it moves), lights, bright.
- **MIDI notes** play it too, over USB and TRS.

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
