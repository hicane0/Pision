<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Documents

## Pision's

| Document | For whom | What |
| --- | --- | --- |
| [README.md](../README.md), [README.zh.md](../README.zh.md) | users | what Pision is, installing, using, known issues, the roadmap; in English and in Chinese |
| [SECURITY.md](../SECURITY.md) | finders of security faults | how to report one in private |
| [CONTRIBUTING.md](../CONTRIBUTING.md) | contributors | what is taken, licence, sign-off, nothing of Apple's |
| [dev-setup.md](dev-setup.md) | builders | tools, all parts in order, a package for others |
| [vision/README.md](vision/README.md) | developers | how visionOS runs here, and one note for each subject |
| [vision/development.md](vision/development.md) | developers | starting and testing by `adb`, options, measuring |
| [pico/headset.md](pico/headset.md) | developers | what the headset itself offers |
| [AGENTS.md](../AGENTS.md) | coding agents | rules, code boundaries, commands, traps |
| [upstream.md](upstream.md) | maintainers | which iDroid release Pision is based on, and how to merge the next |

## iDroid's

These describe the part Pision took over from iDroid. They stay as iDroid wrote them, so they speak of iOS, iPhones and Android phones, and
the Java package they call `dev.idroid.panel` is `dev.pision.app` here.

| Document | What |
| --- | --- |
| [architecture.md](architecture.md) | `ikernel`, the Android app, firmware preparation, the links between them |
| [building.md](building.md) | building every component, `fwprep` |
| [layers.md](layers.md) | which part may know of which other |
| [contracts/](contracts/links.md) | what the parts promise each other: links, GPU, platform, and the list of numbers ([numbers.toml](contracts/numbers.toml)) |
| [development.md](development.md) | `ikernel`'s options, targets, tests, `tools/panel.py` |
| [settings-and-translations.md](settings-and-translations.md) | settings and texts of the app |
| [gpu/README.md](../gpu/README.md) | the GPU part: sources, patches, tests (with additions of ours) |
| [gpu/](gpu/README.md) | faults of GPU drivers and what was done about them |
| [tests/abi/README.md](../tests/abi/README.md) | comparing `ikernel` with Apple's kernel |
| [TRADEMARKS.md](../TRADEMARKS.md) | the name and picture of iDroid |

What concerns only phones or iDroid's other systems is not here but [in iDroid](https://github.com/tiann/iDroid/blob/4303b0f1/docs/README.md): `docs/tvos.md`, `homeview.md`,
`pacga.md`, `docs/gpu/powervr.md`, `mali-panvk.md`, `adreno-740-turnip.md`, and the notes in `guest/airplay`, `camera` and `carplay`.
