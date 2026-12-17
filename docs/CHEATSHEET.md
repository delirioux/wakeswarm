# WakeSwarm cheat sheet (test build)

| Control | Does |
|---|---|
| Keys | play; the swarm flies to your chord. A single note brings its fifth |
| REC, held | the swarm tears loose and climbs; let go and it drops on your chord |
| PLAY | puts it to sleep in a few seconds; any key wakes it |
| OCT- / OCT+ | octave down and up |
| Knob 1 | swarm: how loud it is |
| Knob 2 | wild: how loosely it holds to the chord |
| Knob 3 | lights: how many, 40 to 480 |
| Knob 4 | bright |

Left alone for two minutes it falls asleep by itself, sinking in pitch and light over 50 seconds. MIDI notes play it too.

## For the test

| Control | Does |
|---|---|
| SELECT | swarm voices, 4 to 24. If the FM-1 cannot carry them, it takes voices off by itself |
| PRESETS | the screen's clock: 12, 15, 20 or 30 MHz. Garbled picture: turn it back |
| ALGORITHM | clears `max` and `late` |

The two lines at the bottom: `cpu` the average load, `peak` the heaviest moment of the last half second, `max` the heaviest since
you cleared it, `late` how often the sound was not ready in time (a crack), then pictures per second and how long one takes.

## Update mode and the way back

Hold OCT- and OCT+ for five seconds: the update mode (UBOOT). The installer works while WakeSwarm runs.
