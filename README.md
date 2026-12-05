# karabas-go-core-dx7

Eight DX7 tone generators (TX816 style) for Karabas Go / Mini / Mini G: FM engine in RTL, soft CPU with an on-screen
mouse UI (performances, voice editor, .syx librarian, SysEx over USB MIDI), reverb. Work in progress — see
[docs/PLAN.md](docs/PLAN.md) (Russian).

## Sources and credits

- [tangnano-dx7](https://github.com/deadfatty/tangnano-dx7) (submodule `upstream/tangnano-dx7`): DX7 OPS / EGS
  reimplementation for Tang Nano 20K — operator kernel, routing, envelope generator, tools and testbenches. The
  upstream README states no licence; taken by the project owner's decision (see PLAN.md, «Лицензии»).
- [Dexed](https://github.com/asb2m10/dexed) (GPL-3.0, submodule `upstream/dexed`): EngineMkI + msfa, the
  behavioural reference (`src/sim/dexed_ref`).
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
