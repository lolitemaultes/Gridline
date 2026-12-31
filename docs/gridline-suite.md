# Gridline Suite

The Gridline Suite is Gridline's own instruments and effects as plugins for other music programs; Gridline Suite Mini is the small effects set. Every plugin is a file of its own per format (`Plasma.vst3`, `Plasma.clap` and, on macOS, `Plasma.component`), with its own name, vendor "Gridline", a category, its parameters, factory presets and its editor, and runs the same sound engine and editor code as inside Gridline. Take only the plugins you want: a music program then lists only those.

## Formats and folders

| System | Formats | A plugin's file, for this user |
|---|---|---|
| macOS | VST3, CLAP, Audio Unit (v2) | `~/Library/Audio/Plug-Ins/VST3/Gridline Suite/Plasma.vst3`, `.../CLAP/Gridline Suite/Plasma.clap`, `.../Components/Gridline Plasma.component` |
| Windows | VST3, CLAP | `%LOCALAPPDATA%\Programs\Common\VST3\Gridline Suite\Plasma.vst3`, `...\CLAP\Gridline Suite\Plasma.clap` |
| Linux, FreeBSD, OpenBSD, NetBSD | VST3, CLAP | `~/.vst3/Gridline Suite/Plasma.vst3`, `~/.clap/Gridline Suite/Plasma.clap` |

Each suite has its own folder in each format's plug-in folder (`Gridline Suite`, `Gridline Suite Mini`); the file is named after the plugin without spaces or punctuation (`Hi-hat` is `HiHat`). Audio Units go directly into `Components`, with "Gridline" before their name: macOS does not look for them inside a folder there. Every file carries everything it needs (fonts and translations inside it): copying one file to another computer works. The test `k484_singles` builds plugins one file each and loads them in every format through Gridline's own plugin host.

## Installing from Gridline

Gridline itself carries no plugin files. **Settings > Files > Plugins for other programs** shows, per suite, how many of its plugins are installed and in which formats ("Gridline Suite: 4 of 126 plugins installed (VST3, CLAP)"), and has **Choose plugins...**, **Update** and **Remove all**. Choose plugins opens the picker: tick the formats and the plugins (All and None per group); a running count shows how many plugins of both suites are ticked and how much will be downloaded ("4 of 160 plugins · 137 MB"). **Apply** downloads only the ticked plugins in the ticked formats, from this Gridline version's release, and removes the ones no longer ticked. The download runs in the background with a progress bar and Cancel; nothing half-downloaded is kept.

The first time Gridline starts (after its window is up), it asks once: "Install Gridline's plugins for your other music programs?" **Choose plugins...** opens the picker, **Not now** asks again at the next start, **Never** stops asking (Settings still installs plugins).

When Gridline is updated, the plugins it installed are brought to the new version at the next start, without asking. Gridline downloads from the release only:

- the release's `Gridline-<version>-downloads.json` lists every plugin file in the release's plugin downloads, with its size and SHA-256; that list is checked against the signed `Gridline-<version>-SHA256SUMS` first;
- each plugin's bytes are read from the all-plugins download of this system with HTTP range requests, and every file is checked against its SHA-256 after unpacking. A server that ignores ranges is not used (no silent download of the whole archive);
- a file is moved into place only when it is complete and checked.

Gridline keeps a list of the files it placed (`suite-installed.txt` in its settings folder): updates and removal touch only those files, and only inside this user's plug-in folders. From a terminal:

```sh
gridline suite status [--json]                               # per suite: what is installed, in which formats
gridline suite install --plugins Plasma,Reverb [--formats vst3,clap] [--suite gridline|mini]
gridline suite update                                         # bring every installed plugin to this version
gridline suite remove [--plugins ...] [--formats ...] [--suite ...]   # delete what Gridline placed
```

Automated runs (`--hidden`, screenshots, `GRIDLINE_NO_PLUGIN_SCAN`, `GRIDLINE_NO_SUITE_INSTALL`) never ask and never download. After installing, rescan plugins in the other program.

**Older Gridline versions** put every plugin of a suite in one file (`Gridline Suite.vst3`, `Gridline Suite.clap`, `Gridline Suite.component`). When plugins are installed one by one, such a file in this user's plug-in folders is set aside, renamed to end in `.gridline-old` and listed in `suite-backups.txt` beside the list above, so a music program does not show each plugin twice; it is never deleted. Copies installed for all users (by a package or an installer, in the system's plug-in folders) are never touched: Settings shows them as "installed for all users". The Windows installer of an older Gridline put the one-file suites into Common Files; installing this version sets them aside in the same way, and the next start offers the picker. A file that is already in a plugin's place and is not the one Gridline put there is set aside too, and *Remove* deletes only files Gridline can prove are its own: with a damaged list it deletes none and says so. The suite's own installers follow the same rule: they replace and remove only the files they can prove they placed, set anything else in a plugin's place aside, and put it back if the new file cannot be written.

## Downloads without the app

Every release also has the suites on their own, for other music programs (names for Gridline Suite; Gridline Suite Mini files start with `Gridline-Suite-Mini-`):

| File | What it is |
|---|---|
| `Gridline-Suite-<version>-macos-universal.pkg` | Installer: pick formats (VST3, CLAP, Audio Unit) and plugins, for everyone or for you only |
| `Gridline-Suite-<version>-windows-setup.exe` | Installer for x64 and ARM64: pick formats (VST3, CLAP) and plugins, for everyone or for you only |
| `Gridline-Suite-<version>-linux-<processor>-setup.run`, `-<bsd system>-x86_64-setup.run` | Installer in a terminal: `sh <file>`; `--help` for the scripted options |
| `Gridline-Suite-<version>-<system>-<format>.zip` | Every plugin of one format as its own file, to copy yourself (`README.txt` inside says where each folder goes). On macOS Gridline Suite has two per format, `-instruments` and `-effects`; Suite Mini has one zip with every format per system elsewhere (`-linux-all.zip`) |

An installer installs exactly the plugins and formats you tick, even just one; running it again changes the picks (the files of plugins or formats no longer picked are removed).

### Installing without Gridline

| Installer | Installs to | Remove with |
|---|---|---|
| macOS `.pkg` | `/Library/Audio/Plug-Ins/{VST3,CLAP}/<suite name>` and `Components` (for everyone) or `~/Library/Audio/Plug-Ins/...` (for you only) | `Uninstall <suite name>.command` in `Library/Application Support/Gridline/<suite name>` |
| Windows setup | `C:\Program Files\Common Files\{VST3,CLAP}\<suite name>` (all users) or `%LOCALAPPDATA%\Programs\Common\{VST3,CLAP}\<suite name>` (current user) | Installed apps, "Gridline Suite" or "Gridline Suite Mini" |
| Linux, BSD `.run` | `~/.vst3/<suite name>`, `~/.clap/<suite name>` (default, no root) or `/usr/local/lib/{vst3,clap}/<suite name>` (`--system`) | `--uninstall`, or `uninstall` in `~/.local/share/gridline/suite/<suite id>` |

The installers never touch `/usr/lib`, which belongs to the package manager. An older one-file suite in the same folders would show every plugin twice: the installer that put it there removes it, and any other copy (Gridline's, or one copied by hand) is set aside, renamed to end in `.gridline-old`, never deleted. Each installer has a box for the plugins' daily update check (on by default). The macOS installer is not signed by Apple: if macOS says it cannot verify it, use System Settings > Privacy & Security > Open Anyway. Plugins installed by it carry no download flag, so music programs open them directly.

## What each plugin does

- **Audio:** instruments have a stereo output and take MIDI (notes, pitch bend, controllers). Effects have a stereo input and output; the effects that use a sidechain have a stereo sidechain input (marked below). Effects that play from notes also take MIDI.
- **Parameters:** every parameter of the plugin as a host parameter, with its name, unit, range, steps or choices and value text, automatable with begin and end of each gesture. Effects add **Mix** and **Bypass** (the format's bypass switch). Parameter ids are the parameter's index in Gridline (Mix and Bypass are 1048576 and 1048577), so automation stays attached across versions.
- **Presets:** the plugin's factory presets in the editor's preset menu; the Audio Unit also lists them as factory presets.
- **State:** the plugin's state exactly as Gridline saves it in a project (JSON: parameters, sample references by path, the plugin's own data), with Mix, Bypass and the editor's zoom. A suite plugin also loads a Gridline preset file's state of the same plugin.
- **Files in the state:** a state may carry the files it refers to (`"files"`: each file's path as the state names it, its name, size, SHA-256 and the bytes in base64), as Gridline writes it into FL Studio projects (up to 64 MB of files per plugin). When a referenced file is not on the computer, the plugin writes the carried copy into its cache (`<cache>/gridline/suite-files/<first 16 hex digits of the SHA-256>/<file name>`, where `<cache>` is `~/.cache`, `$XDG_CACHE_HOME` or `%LOCALAPPDATA%`) and plays it from there. An existing file in the cache is reused only when its content is the same and is never overwritten; nothing is written outside the cache. The files are written while the host loads the plugin, never while it plays. When the host saves the plugin again, the files it came with are carried again, so the project keeps working on the next computer. Older suite versions ignore the key and use the paths.
- **Latency** is reported to the host and updated when it changes; effects report a tail.
- **Editor:** the plugin's editor from Gridline, with its header (presets, menu) and, for sample-based instruments, a sample loader. The window is resizable: the editor zooms to fit (0.5 to 3 times) and keeps its proportions.
- **Cipher** (the vocoder) plays its carrier from the host's MIDI when its **Carrier MIDI port** parameter is 0 (the default, -1, uses the keys stored in the plugin); **Plumb** and **Tideline** hear the host's MIDI by default.

## Identifiers

Identifiers come from the plugin type `gl.<name>` alone, never from the suite, so they never change, and a type can move to another suite without hosts losing it.

| Format | Identifier |
|---|---|
| CLAP | `org.gridline.suite.<name>` |
| VST3 | class id `47524944-4C494E45-53554954-<hash>` (`GRIDLINESUIT` + hash) |
| Audio Unit | manufacturer `GrLn`, type `aumu` (instrument), `aufx` (effect) or `aumf` (effect that takes MIDI), subtype four characters `[a-z][a-z0-9]{3}` from the hash |

`<hash>` is the 32-bit FNV-1a hash of the type (`gl.comp`). Gridline's own plugins (Gridline and Gridline FX) are `org.gridline.gridline` / `org.gridline.gridline-fx`, VST3 `GRIDLINEPLUG` 1 and 2 and Audio Units `GrIn` / `GrFx` (upper case), so they never collide with suite members; the test `suite` checks this, and that the members' identifiers are unique. `gridline suite-info gridline` prints every member with its identifiers.

## Members

126 plugins: 54 instruments and 72 effects. The CLAP id is `org.gridline.suite.` followed by the type without `gl.`; the VST3 class id ends in the hash shown; the Audio Unit is `aumu` (instruments), `aufx` or `aumf` (effects that take MIDI) with the subtype shown and manufacturer `GrLn`. Effects also have Mix and Bypass besides the parameters counted here.

### Instruments

| Plugin | Type | Category | VST3 hash | AU | Parameters | Presets | Notes |
|---|---|---|---|---|---|---|---|
| Tercet | `gl.synth` | Synth | `B52A16F6` | `kcxv` | 48 | 6 |  |
| Sampler | `gl.sampler` | Sampler | `C34DF060` | `eo8f` | 62 | 5 |  |
| Kick | `gl.kick` | Drums | `11F6C47E` | `gmiq` | 17 | 4 |  |
| Snare | `gl.snare` | Drums | `C09D119D` | `lzf8` | 16 | 4 |  |
| Hi-hat | `gl.hat` | Drums | `F0DB98CD` | `n27g` | 11 | 4 |  |
| Clap | `gl.clap` | Drums | `E4AE75BE` | `e7m2` | 11 | 4 |  |
| Pluck | `gl.pluck` | Synth | `8CEFA7D1` | `vwai` | 9 | 4 |  |
| Abacus | `gl.pads` | Drums | `F1E5D9D2` | `ke2u` | 1731 | 4 |  |
| FM Synth | `gl.fm` | Synth | `B7737B3D` | `trgi` | 74 | 5 |  |
| Acid Bass | `gl.acid` | Synth | `0C64F93D` | `bogp` | 105 | 4 |  |
| Keys | `gl.keys` | Synth | `7D2CDE14` | `asyi` | 20 | 4 |  |
| Kerf | `gl.slicer` | Sampler | `3FDD38A0` | `m86j` | 2054 | 5 |  |
| Granular | `gl.granular` | Sampler | `5209A718` | `yysw` | 22 | 4 |  |
| Analog Synth | `gl.analog` | Synth | `9A8F41C8` | `qmex` | 107 | 12 |  |
| Isoline | `gl.wavetable` | Synth | `D8849DCB` | `fxgu` | 131 | 11 |  |
| Lattice | `gl.matrixfm` | Synth | `04916A50` | `ecpg` | 1150 | 5 |  |
| Hybrid Synth | `gl.gms` | Synth | `7D987301` | `fc7b` | 140 | 6 |  |
| Twin VA | `gl.twinva` | Synth | `A2C5B267` | `bdhi` | 81 | 5 |  |
| Saw Swarm | `gl.sawswarm` | Synth | `060EB547` | `tca2` | 96 | 5 |  |
| Finger Bass | `gl.fingerbass` | Synth | `DDB150DE` | `ejwe` | 3 | 4 |  |
| DCO Synth | `gl.dcosynth` | Synth | `839D8968` | `cthl` | 174 | 6 |  |
| Warm Trio | `gl.warmsynth` | Synth | `23C25569` | `f4pu` | 58 | 5 |  |
| FM Duo | `gl.fmduo` | Synth | `4BD8389F` | `vn98` | 22 | 5 |  |
| Hex Synth | `gl.hexsynth` | Synth | `E2466BD1` | `jyhs` | 340 | 4 |  |
| Pocket Synth | `gl.pocketsynth` | Synth | `45CB268C` | `q8fk` | 43 | 4 |  |
| Pixel Tone | `gl.pixeltone` | Synth | `32E51138` | `kpr6` | 8 | 3 |  |
| Sample Keys | `gl.samplekeys` | Synth | `C0DE6BFE` | `itjr` | 15 | 3 |  |
| Multisampler | `gl.multisampler` | Sampler | `F917CD0F` | `heid` | 33 | 5 |  |
| Folio | `gl.waveprogram` | Sampler | `AC529E57` | `donl` | 32 | 4 |  |
| Scratch Sampler | `gl.scratch` | Sampler | `F5360B4A` | `ifqo` | 15 | 5 |  |
| Junction | `gl.patcher` | Utility | `3C044259` | `b2ic` | 142 | 3 |  |
| Facet | `gl.additive` | Synth | `21B8E884` | `kflo` | 155 | 10 |  |
| Halftone | `gl.harmor` | Synth | `43035B7F` | `vj23` | 259 | 5 |  |
| Image Synth | `gl.imagesynth` | Synth | `C1937EC1` | `l1pj` | 18 | 9 |  |
| String Model | `gl.string` | Synth | `3407BBF9` | `dd3v` | 40 | 12 |  |
| Drum Model | `gl.drumkit` | Drums | `7697A654` | `eqch` | 329 | 8 |  |
| Membrane Pad | `gl.membranepad` | Drums | `1CEFC772` | `yfth` | 40 | 5 |  |
| Membrane Kit | `gl.membranekit` | Drums | `FDE7F43F` | `h6xx` | 720 | 3 |  |
| Kick Sculptor | `gl.kicksculpt` | Drums | `4B009801` | `b2vl` | 24 | 4 |  |
| Sweep Kick | `gl.sweepkick` | Drums | `44422846` | `uz3b` | 8 | 5 |  |
| Twin String | `gl.twinstring` | Synth | `BAF0059B` | `bvdq` | 115 | 6 |  |
| Pluck Model | `gl.plucker` | Synth | `DD9F486A` | `wwtf` | 5 | 5 |  |
| Step Bass | `gl.stepbass` | Synth | `FE262599` | `jqwa` | 47 | 5 |  |
| Alloy | `gl.alloy` | Synth | `C00D7B67` | `lg6g` | 120 | 5 |  |
| Spectra Morph | `gl.spectramorph` | Synth | `F85EADC2` | `gogd` | 28 | 3 |  |
| Grain Scanner | `gl.grainscan` | Sampler | `42FB5F62` | `ehjo` | 23 | 4 |  |
| Spline Scratch | `gl.splinescratch` | Sampler | `10B6BE51` | `ng3f` | 8 | 3 |  |
| Seltmann | `gl.seltmann` | Sampler | `A19C8FCA` | `mtkg` | 21 | 6 |  |
| Turntable (old) | `gl.turntable` | Sampler | `A2221311` | `xz8n` | 21 | 5 | kept for old projects |
| Platter | `gl.platter` | Sampler | `74A19BB4` | `q8wc` | 76 | 6 | Takes MIDI from DJ controllers |
| Plasma | `gl.plasma` | Synth | `F95755DE` | `cw2s` | 2216 | 24 |  |
| Tracker Sampler | `gl.tracker` | Sampler | `94EC410C` | `krvy` | 7 | 6 |  |
| Patch Player | `gl.patchplayer` | Sampler | `E6FFAC77` | `xae4` | 30 | 5 |  |
| Scribe | `gl.scribe` | Pitch | `A245274E` | `s4gk` | 8 | 8 |  |

### Effects

| Plugin | Type | Category | VST3 hash | AU | Parameters | Presets | Notes |
|---|---|---|---|---|---|---|---|
| Parametric EQ | `gl.eq` | Filter | `D36FD5BA` | `izjk` | 86 | 6 |  |
| Filter | `gl.filter` | Filter | `A3573D62` | `sujd` | 14 | 6 |  |
| Compressor | `gl.comp` | Dynamics | `571A3C67` | `pyjy` | 15 | 4 | sidechain |
| Limiter | `gl.limiter` | Dynamics | `58B8C450` | `o7rc` | 26 | 5 | sidechain |
| Gate | `gl.gate` | Dynamics | `98DDA067` | `f30h` | 10 | 3 |  |
| Tracer | `gl.delay` | Delay & reverb | `59E737DF` | `fz0o` | 75 | 7 |  |
| Reverb | `gl.reverb` | Delay & reverb | `88E559C4` | `awnm` | 38 | 6 |  |
| Chorus | `gl.chorus` | Modulation | `7ACB76E2` | `e5pl` | 18 | 6 |  |
| Flanger | `gl.flanger` | Modulation | `563D9DC9` | `ltg1` | 20 | 5 |  |
| Phaser | `gl.phaser` | Modulation | `D679336F` | `dwgk` | 23 | 5 |  |
| Distortion | `gl.dist` | Distortion | `470D4020` | `qqwy` | 13 | 4 |  |
| Bitcrusher | `gl.bitcrush` | Distortion | `B78EB91A` | `m5fz` | 16 | 7 |  |
| Clipper | `gl.clipper` | Dynamics | `1CEDF6A5` | `lbae` | 6 | 3 |  |
| Stereo Width | `gl.stereo` | Misc | `DB6C2BEC` | `whm0` | 18 | 6 |  |
| Transient Shaper | `gl.transient` | Dynamics | `706D3E2E` | `q9g7` | 10 | 5 |  |
| Multiband Compressor | `gl.multiband` | Dynamics | `C3836306` | `qx6b` | 37 | 4 |  |
| Analyzer | `gl.analyzer` | Misc | `BF652842` | `kusd` | 8 | 5 |  |
| Graphic EQ | `gl.geq` | Filter | `6B84CEF3` | `ndtb` | 11 | 4 |  |
| Waveshaper | `gl.waveshaper` | Distortion | `9FB72D10` | `yij8` | 29 | 5 |  |
| Auto Pan | `gl.autopan` | Modulation | `41A9A4E6` | `qpof` | 14 | 5 |  |
| Shaper | `gl.shaper` | Filter | `ABFDD055` | `bwp0` | 85 | 4 |  |
| Shuttle | `gl.timegate` | Modulation | `BA72D1CE` | `ckvy` | 41 | 6 |  |
| Maximizer | `gl.maximizer` | Dynamics | `99C93FC8` | `cpa8` | 40 | 4 |  |
| Freq Shifter | `gl.freqshift` | Modulation | `BEA0D5E2` | `syyr` | 19 | 4 |  |
| Sub Focus | `gl.lowlift` | Filter | `AEFDBEFB` | `v99h` | 26 | 4 |  |
| Tuner | `gl.tuner` | Misc | `A7592FE4` | `gpxs` | 5 | 4 |  |
| Utility | `gl.utility` | Misc | `66AFDAB8` | `eg1h` | 11 | 4 |  |
| Convolver | `gl.convolver` | Delay & reverb | `6933D242` | `e5ha` | 27 | 6 |  |
| Multi Delay | `gl.multidelay` | Delay & reverb | `F7B01398` | `gjvx` | 257 | 6 |  |
| Band Delay | `gl.banddelay` | Delay & reverb | `F7ACE9FE` | `u3pr` | 24 | 5 |  |
| Cloister | `gl.hall` | Delay & reverb | `CA76AE4B` | `nxrg` | 63 | 6 | sidechain |
| Ensemble | `gl.ensemble` | Modulation | `D2192A4F` | `b921` | 24 | 5 |  |
| Bucket Chorus | `gl.bbdchorus` | Modulation | `A6BE001A` | `iz3e` | 19 | 6 |  |
| Swirl | `gl.swirl` | Modulation | `F5B54E87` | `nz8j` | 16 | 5 |  |
| Retro Phaser | `gl.vphaser` | Modulation | `E132AEF1` | `ll7v` | 44 | 6 |  |
| Cipher | `gl.vocoder` | Spectral | `3E0875BC` | `oxh8` | 70 | 6 | sidechain, MIDI in |
| Pitch Shifter | `gl.pitch` | Spectral | `CE5B40E6` | `y10a` | 24 | 6 |  |
| Plumb | `gl.pitcher` | Spectral | `25320011` | `j2sp` | 61 | 6 | MIDI in |
| Turntable FX (old) | `gl.scratcher` | Spectral | `F6DC4F1D` | `v6zh` | 13 | 5 | kept for old projects |
| Turntable | `gl.turntablefx` | Misc | `662E72D7` | `ztci` | 18 | 5 |  |
| Stereo Spread | `gl.spread` | Spectral | `5CA9EDFF` | `xuiv` | 18 | 6 |  |
| Hit Repeater | `gl.hitloop` | Delay & reverb | `5E1CF78B` | `ft5w` | 28 | 4 | sidechain |
| Crest | `gl.master` | Dynamics | `BD005956` | `ksx9` | 295 | 6 |  |
| Loudness | `gl.emphasis` | Dynamics | `2B2F87CE` | `geek` | 25 | 5 |  |
| Enhance | `gl.enhance` | Dynamics | `7E374FCA` | `if6w` | 304 | 5 |  |
| Pedal Rack | `gl.amprack` | Distortion | `97D4B7BD` | `xxs6` | 347 | 6 |  |
| Overdrive | `gl.overdrive` | Distortion | `EA200D1E` | `we2c` | 9 | 5 |  |
| Clip Dist | `gl.fastdist` | Distortion | `A23A8162` | `wkrz` | 10 | 6 |  |
| Pinch | `gl.squeeze` | Distortion | `9CC0CC04` | `y0j9` | 23 | 6 |  |
| Multi FX | `gl.effector` | Misc | `B5B0D948` | `es05` | 24 | 6 |  |
| Transient Split | `gl.transplit` | Dynamics | `542E98EB` | `fhgk` | 73 | 6 | sidechain |
| Pocket FX | `gl.pocketrack` | Multi FX | `4DA44541` | `hz03` | 140 | 6 |  |
| Junction FX | `gl.patcherfx` | Utility | `ABCF70CF` | `fzii` | 142 | 3 |  |
| Sidechain Ducker | `gl.scduck` | Dynamics | `6385C947` | `ztiq` | 7 | 4 | sidechain |
| Curve EQ | `gl.drawneq` | Filter | `CAECD9B6` | `qtlu` | 99 | 5 |  |
| Morph EQ | `gl.bankeq` | Filter | `07342630` | `u8zw` | 945 | 6 |  |
| Biquad Filter | `gl.freefilter` | Filter | `BEFCC9D8` | `u8sq` | 7 | 6 |  |
| Quick Lowpass | `gl.fastlp` | Filter | `04948A32` | `y3rm` | 5 | 4 |  |
| Bass Boost | `gl.bassboost` | Filter | `A27E7FF6` | `sc0n` | 3 | 4 |  |
| Graticule | `gl.scope` | Visual | `6444AF14` | `oxs1` | 33 | 6 |  |
| Spectrogram | `gl.spectro` | Visual | `461C0BA6` | `q9rx` | 7 | 4 |  |
| Level Meter | `gl.meter` | Visual | `DE8773C1` | `jqdz` | 5 | 4 |  |
| Clock | `gl.clock` | Visual | `B733FFA6` | `cwz2` | 2 | 4 |  |
| Notes | `gl.notes` | Visual | `434BD40D` | `dr00` | 1 | 2 |  |
| Mute | `gl.mute` | Misc | `E2DBA6F9` | `noqu` | 3 | 4 |  |
| Stereo Matrix | `gl.stereomatrix` | Misc | `07BDDB15` | `f2tc` | 11 | 6 |  |
| Octa Filter | `gl.octafilter` | Filter | `E5FD1DB3` | `lui5` | 481 | 6 |  |
| Loupe | `gl.edison` | Misc | `A9077CCC` | `c3t1` | 9 | 5 |  |
| Tideline | `gl.tideline` | Dynamics | `84DEDC4E` | `wyfy` | 40 | 11 | sidechain, MIDI in |
| Terrace | `gl.terrace` | Dynamics | `D023C5C6` | `w6wy` | 160 | 32 | sidechain |
| Autox | `gl.autox` | Pitch | `3F718C5D` | `nasq` | 62 | 10 |  |
| Furrow | `gl.furrow` | Filter | `24D36F1B` | `ftvl` | 117 | 6 | sidechain, MIDI in |

## Not in the suite

Plugins that only make sense inside Gridline are left out: routing and controller plugins that drive other Gridline parameters, note effects, the multi-output and send plugins and the stand-ins for third-party plugins. `gridline suite-info gridline --excluded` lists them with the reason.

## Adding a plugin, or another suite

- Every built-in instrument and effect joins the suite `gridline` unless it is excluded (`kExcluded` in `src/core/PluginSuite.cpp`).
- To put a plugin in another suite, add one line to `kAssignments` in `src/core/PluginSuite.cpp`: `{"gl.<name>", "<suite id>"}`.
- A new suite is one line in `kSuites` (`{"<id>", "<bundle name>", "<macOS bundle id>"}`) and one `gridline_suite(<id> "<bundle name>" <bundle id>)` line in `cmake/GridlinePlugins.cmake`. Its plugins are then built one file each by the `gridline_singles` target (`build/plugins/singles/<format>/<suite name>/`), and the release, the installers (`tools/release/suite-installer.py`), the zips (`tools/release/package-plugins.py`), the release's download list (`tools/release/downloads.py`) and the app's picker pick the suite up from the catalogue (`gridline suite-info <id> --json`); the installers and zips need one line in their `SUITES` tables for the file names. The one-file `<bundle name>.vst3` / `.clap` / `.component` targets are still built for tests (the test `suite`); no download or package carries them.
- For packagers: `gridline suite check-release <folder>` takes a release's files (the zips, `Gridline-<v>-downloads.json`, `Gridline-<v>-SHA256SUMS`) and lets the app's own installer take plugins out of them for every system; the release job runs it before anything is uploaded.
