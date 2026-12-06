# DX7 x8 core for Karabas Go / Mini / Mini G

[Русская версия](README.ru.md)

Eight Yamaha DX7 tone generators in one FPGA, like the TX816 rack, for the Karabas Go board family (Xilinx Spartan-6
XC6SLX25). The FM engine is in RTL: 128 voices of 6 operators, bit exact to a C model that plays like Dexed's
"Mark I" engine. A VexRiscv soft CPU runs the tone generators, the MIDI and a mouse driven screen: the performance
mixer, the voice editor and the voice bank librarian. Banks and performances are files on the SD card in MiniDexed's
formats.

| Board | Video | Sound |
|---|---|---|
| Karabas Go | VGA | I2S DAC (PCM5102) |
| Karabas Mini | HDMI | HDMI, analog output (sigma-delta) |
| Karabas Mini G | HDMI | HDMI, I2S DAC (PCM5102) |

The core file `src/dx7.kg` is one file for all three boards.

Status: checked on Mini G (all screens, 8 tone generators with a USB MIDI keyboard, reverb, performances, SysEx). The
Go and Mini builds have not been run on a board yet.

## Getting started

1. Copy `dx7.kg` to the root of the SD card of the board.
2. Put DX7 voice banks (`.syx`, 32 voices, 4104 bytes; the 4096-byte headerless kind works too) on a FAT card in the
   **SD2** slot, in `/sysex/voice/` as MiniDexed names them (`000001_rom1a.syx`, …). Without that folder the core
   looks in `/dx7/`, then in the root.
3. Choose DX7 x8 in the core menu. Connect a USB mouse and a USB MIDI keyboard (a USB keyboard helps for names).

## Screens

- **PERFORMANCE**: eight mixer strips, one a tone generator (TG): its voice (click the name: the library; the wheel
  over it: the next voice), MIDI channel (or omni / off), key range, transpose, detune, the key range bar, pan, reverb
  send, volume fader and level meter (the number over it: the keys down). Under the strips: the selected TG's pitch
  bend and controller settings (mod wheel, foot, breath, aftertouch to pitch / amp / EG bias), the filter (cutoff 99 =
  off, resonance), portamento time (0 = off), mono, glissando, the reverb, and the performance: Load, Save, Save as.
- **VOICE**: the voice of the selected TG: the algorithm (click an operator), the six operators (mode, frequency,
  detune, level, velocity, AMS, rate scaling), the selected operator's envelope (drag its points: up and down the
  level, left and right the rate) and keyboard scaling, the LFO and the pitch EG. **Init**, **Store** (into the
  voice's slot of its bank file), **Send USB** (a voice dump to the PC). An edit sounds from the next note.
- **LIBRARY**: the banks on the card and their 32 voices. Double click a voice (or Load to TG) to play it; drag a
  voice onto another slot to move it, with Ctrl to copy it; Copy / Paste; Save, Save as, New (32 INIT voices), Delete
  (asks first), Send USB (a bank dump). Browsing changes no TG until a voice is loaded.

Numbers: the wheel over them, or drag up / down. Keys: **Tab** the next screen, **1**..**8** select a TG; in a
text field Enter / Esc / Backspace.

## MIDI

- A USB MIDI keyboard on the board plays the TGs by their channels: notes, velocity, pitch bend, mod wheel, foot,
  breath, aftertouch, sustain, all notes off.
- The board is also a USB MIDI device for a PC ("Karabas MIDI", needs the MCU firmware v26120517 or later):
  - DX7 SysEx: voice and bank dumps in both directions, parameter changes, dump requests;
  - a bank received by SysEx shows in the library as "midi", the last bank.
- OSD **MIDI thru**: the notes also go to the DIN MIDI out and
  to the General MIDI synth chip, whose sound is mixed in.

## Performances

MiniDexed's `performance.ini` format and banks: a bank is a folder `SD2:/performance/NNN_Name` (MiniDexed's
`001_Seed`, `002_Greenhouse`, … can be copied as they are), its performances `NNNNNN_Name.ini`; `SD2:/performance.ini`
is "Default", the first performance of the first bank. Files right in `SD2:/performance` are the bank "performance".
Load shows the banks and their performances; Save as adds a file at the end of the bank of the loaded performance. A performance keeps the eight TGs (voice data included), their mixer settings
and the reverb. Portamento (time, glissando), mono mode and the filter (cutoff / resonance: MiniDexed's 4-pole low
pass on each TG, before its pan) work as in MiniDexed. The compressor setting, which the core does not have, is kept in
the file and shown grey.

## Sound

48 kHz. The eight TGs are mixed in stereo with their pans; a reverb (Freeverb style, its lines in the SDRAM) on the
send. Each TG has its low pass filter (Synth_Dexed's PluginFx in fixed point, in the engine; cutoff 99 turns it
off), before its pan and send. The volume follows the MIDI curve ((v / 127)², the middle of a fader is −12 dB), and the reverb send is taken
after it. The Mini G / Go DAC runs from its own exact 12.288 MHz clock.

## Keys and OSD

OSD: **Reset**, **MIDI thru**.

## How the core works

- **The FM engine** (`src/rtl/dx7_fm.v`): 768 operator slots a sample, envelopes on every sample, Dexed's EngineMkI
  sine and exp tables, the 32 algorithms and feedback; per TG gains and a level meter. Its C model
  (`src/sim/engine`) is checked against Dexed's code (`src/sim/dexed_ref`), and the RTL against the model
  (`src/sim/tb_fm`), bit exact.
- **The CPU** (VexRiscv, RV32IM, 75 MHz) runs the TGs (voice allocation, LFO, pitch EG, controllers) in a 750 Hz tick
  interrupt, and the screen in its main loop. The screen is 640 × 480 with a palette in the SRAM, a hardware cursor
  and the OSD over it.
- **The design plan,** in Russian: [docs/PLAN.md](docs/PLAN.md); the approved screen sketches: `docs/sketches`.

## Building

- ISE 14.7: `make -C src minig` (or `go`, `mini`, `all`); the firmware ROM first with `make -C src rom`.
- The firmware needs the xPack RISC-V GCC (`src/fw/Makefile`).
- Benches (`src/sim`): the ISS `iss` (the firmware with the engine's C model, an SD image, mouse and key scripts),
  Verilator: the SoC `tb_rtl`, the engine against its model `tb_fm`, the reverb `tb_rvb`.

## Sources and credits

- [tangnano-dx7](https://github.com/deadfatty/tangnano-dx7) (submodule `upstream/tangnano-dx7`): DX7 OPS / EGS
  reimplementation for Tang Nano 20K — operator kernel, routing, envelope generator, tools and testbenches. The
  upstream README states no licence; taken by the project owner's decision (see PLAN.md, «Лицензии»).
- [Dexed](https://github.com/asb2m10/dexed) (GPL-3.0, submodule `upstream/dexed`): EngineMkI + msfa, the
  behavioural reference (`src/sim/dexed_ref`); the algorithm pictures (`src/tools/mkalgo.py` from `AlgoDisplay.cpp`).
- [MiniDexed](https://github.com/probonopd/MiniDexed) (GPL-3.0): TX816 / performance behaviour and file formats.
- Ken Shirriff's YM21280 die analysis (righto.com).
- [karabas-go-core-ft2](https://github.com/andykarpov/karabas-go-core-ft2): the SoC (VexRiscv, SDRAM / SRAM, video,
  audio, the ISS and the Verilator bench) this core is forked from.
- [VexRiscv](https://github.com/SpinalHDL/VexRiscv) (MIT, `src/rtl/vexriscv/LICENSE`), [FatFs](http://elm-chan.org/fsw/ff/)
  (ChaN, BSD-1-clause style, `src/fw/fatfs`), the SD / SPI code of xdemax's player core (MIT, `LICENSE.player-MIT`).
- [Terminus Font](https://terminus-font.sourceforge.net/) (SIL OFL 1.1, `src/fw/font/OFL-Terminus.txt`).

Yamaha DX7 factory voice banks are not part of this repository.

## Licence

GPL-3.0 (see LICENSE).
