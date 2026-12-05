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

Yamaha DX7 factory voice banks are not part of this repository.

## Licence

GPL-3.0 (see LICENSE).
