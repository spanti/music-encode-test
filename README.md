# MIDI Waterfall Visualizer Pro

**English** | [简体中文](./README_zh.md)

![MIDI Waterfall Visualizer Pro](./images/image.png)

A lightweight, single-file **MIDI music synthesizer and piano waterfall visualizer** built in **C** and **raylib**. With zero dependency on external system sound services, it features a built-in wavetable synthesis engine, real-time audio-visual synchronization, drag-and-drop hot-swapping for SoundFonts and MIDI files, interactive mouse piano playing, and glowing particle effects.

---

## Core Features

* **Zero-Dependency Single-File Architecture**: All core logic and the pure raylib immediate-mode UI are implemented in a single source file [`src/visualizer.c`](src/visualizer.c), relying only on `raylib` and the header-only libraries `tsf.h` (TinySoundFont) and `tml.h` (TinyMidiLoader).
* **Multi-Track SoundFont Wavetable Synthesis**: Full parsing of standard `.mid` events (note on/off, velocity, pitch bend, controllers, multi-channel program changes, and Channel 10 percussion/drums), rendering real-time 44.1kHz 32-bit float stereo audio output.
* **Classic Falling Synthesia & Dual-Mode Crystal Waterfall**:
  * **Dual-View Hot-Switching**: Opens by default in **Classic Falling Synthesia** view (pre-parsed note start/end times with variable-tempo beat and measure grid lines), while retaining the **Rising Waterfall** mode; switch in real time via `M` or the HUD button (`FALLING / RISING`).
  * **3-Layer Crystal Glass Gradient Note Bars** (unified across both falling and rising modes):
    * **Bottom Outer Glow**: Batched under `BLEND_ADDITIVE` for soft diffused outer glow that flares brightly upon hitting the keyboard line.
    * **Middle Hue-Shifted Glass Body + Bevel Border**: True rounded vertical smooth gradient via `rlgl.h` (from bright bottom refraction to deep hue-shifted translucent tail) topped with a `1px` specular glass highlight border.
    * **Top Center Gradient Wick + Bright Attack Cap**: A crisp white center wick fading from bottom to top, paired with a `4~6px` pure white rounded attack cap at the base, reflecting MIDI velocity and `2px` legato micro-gaps on repeated keys.
  * **88-Key 3D Piano Keyboard** (MIDI notes 21–108), featuring physical key-press depression feedback, glow decay, and an adjustable lookahead window (`[-]` / `[=]`, default `2.5s`).
  * **16-Channel Independent Colors & Layered Display**: Distinct white-key coloring across all 16 MIDI channels, with high-saturation deep jewel-crystal variants for black keys to avoid washed-out tones; muted or non-solo channels appear as low-opacity dark glass ghost notes.
  * **Additive Blend Particle Effects**: Expanding energy ripples and gravity-arc spark particles burst on key triggers, alongside a real-time spectrum/waveform oscilloscope and a `tsf_active_voice_count()` polyphony meter.
* **Real-Time Instrument Timbre Locker & Mixer UI**:
  * **Collapsible Translucent Floating Panel**: Press `Tab` / `I`, click the HUD `TIMBRE [I]` button, or click any of the 16 channel color swatches on the left side of the HUD to open and jump straight to that channel without obstructing the bottom 88-key piano.
  * **Per-Channel & Global Override**: Supports independent timbre locking (`[L]`), mute (`[M]`), and solo (`[S]`) for `CH 1 ~ 16`, plus one-click global override for all melodic channels (automatically skipping `CH 10` drums) and one-click `RESET ALL`.
  * **SF2 Preset Search & Smart Hot-Swap**: Scroll through the complete preset list of the active `.sf2` with the mouse wheel, filter in real time by keyword, and click to apply and auto-lock; locks persist when dropping a new `.mid` file and automatically reset when dropping a new `.sf2`.
* **MIDI Playlist & Built-in File/Folder Browser**:
  * **Left Collapsible Drawer**: Press `P` or click HUD `LIST [P]` to toggle (usable simultaneously alongside the right timbre panel without overlap), supporting scroll wheel navigation, click-to-play track switching, single-item removal, and clearing the list.
  * **Three Playback Modes & Auto-Advance**: Defaults to **LIST LOOP**, cycling via `L` or the HUD button through **LIST LOOP → SINGLE LOOP → SHUFFLE**; automatically advances on track completion (`[` / `]` for manual previous/next track).
  * **In-App Pure raylib File Browser**: Press `O` or click HUD `OPEN [O]` / panel `OPEN` to launch an integrated UI overlay that keeps background animations running smoothly; supports directory traversal (`[..]` and quick Windows drive switching), clicking a `.mid`/`.midi` file to append (deduplicated) and play, clicking a `.sf2` file to hot-swap SoundFonts, and one-click **Import Current Folder** (with optional subdirectories, sorted by filename).
* **Full Interactive Experience**:
  * **Drag-and-Drop & CLI Batch Loading**: Drop a single `.mid`, `.sf2`, or an entire folder directly onto the window, or pass folders / multiple `.mid` paths via command-line arguments.
  * **Live Mouse Piano Playing**: Click or drag (glissando) across the bottom piano keys to play live using the currently selected channel or global locked timbre, complete with particle effects.
  * **Interactive Seek Bar & Playback Controls**: Click or drag the progress bar to seek anywhere, adjust playback speed (preserving pitch), and control master volume.

---

## Shortcuts & Controls

| Key / Action | Function |
| :--- | :--- |
| `Space` | Pause / Resume playback |
| `←` / `→` | Seek backward / forward 5 seconds |
| `↑` / `↓` | Increase / Decrease master volume |
| `1` / `2` / `3` | Switch playback speed (`0.5x` / `1.0x` / `1.5x`) |
| `L` or HUD button | Cycle playback mode: **LIST LOOP → SINGLE LOOP → SHUFFLE** |
| `[` / `]` | Switch to previous / next track |
| `P` or HUD `LIST` | Open / Close left **MIDI Playlist Drawer** |
| `O` or HUD `OPEN` | Open in-app **File / Folder Browser** |
| `M` or HUD button | Toggle **Classic Falling (`FALLING`)** / **Rising Waterfall (`RISING`)** |
| `-` / `=` | Slower / Faster fall speed (adjust lookahead window `0.8s ~ 6.0s`) |
| `Tab` / `I` / HUD channel swatch | Open or close right **Timbre Locker & Mixer Panel** (and focus that channel) |
| `ESC` | Close browser modal / Unfocus search / Close floating panels |
| Click / Drag progress bar | Seek to any playback position |
| Click / Glissando on piano keys | Play live with the active selected channel (or global locked) timbre |
| Drop `.mid` / folder / `.sf2` | Append & play track, import folder to playlist, or hot-swap SoundFont |

---

## Project Structure & Dependencies

Before building, ensure the project directory contains the following files:

```text
├── src/visualizer.c   # Main application source (single-file modular implementation)
├── nob.c / nob.h      # Single-file build script
├── tsf.h              # TinySoundFont header-only wavetable synth library
├── tml.h              # TinyMidiLoader header-only MIDI parser library
└── resources/         # Default SoundFont (.sf2) and sample MIDI files (.mid)
```

### Quick Download Dependencies & Default SoundFont

```bash
# Download TinySoundFont and TinyMidiLoader headers
curl -O https://raw.githubusercontent.com/schellingb/TinySoundFont/master/tsf.h
curl -O https://raw.githubusercontent.com/schellingb/TinySoundFont/master/tml.h

# Download lightweight General MIDI SoundFont (~5.7 MB)
curl -L -o TimGM6mb.sf2 https://raw.githubusercontent.com/musescore/MuseScore/master/share/sound/TimGM6mb.sf2
```

---

## Build & Run

### nob
You can build the project using the single-header C build library `nob.h`:
```bash
# Linux
$ cc -o nob nob.c
$ ./nob
./build/visualizer ./resources/TimGM6mb.sf2 ./resources/LightningStrikes.mid
# Windows
$ cc -o nob.exe nob.c
$ ./nob.exe
./build/visualizer.exe ./resources/TimGM6mb.sf2 ./resources/LightningStrikes.mid
# Or load an entire directory into the playlist:
./build/visualizer.exe ./resources/TimGM6mb.sf2 ./resources/
```

### Linux (GCC)

Requires `raylib` development libraries pre-installed:

```bash
gcc visualizer.c -o visualizer -O2 -L. -lraylib -lGL -lm -lpthread -ldl -lrt -lX11
./build/visualizer ./resources/TimGM6mb.sf2 ./resources/LightningStrikes.mid
```

### Windows (MinGW-w64)

```bash
gcc visualizer.c -o visualizer.exe -L. -O2 -lraylib -lopengl32 -lgdi32 -lwinmm
./build/visualizer.exe ./resources/TimGM6mb.sf2 ./resources/LightningStrikes.mid
```

### macOS (Clang)

```bash
clang src/visualizer.c -o visualizer -O2 -L. -lraylib -framework OpenGL -framework Cocoa -framework IOKit -framework CoreVideo
./visualizer ./resources/TimGM6mb.sf2 ./resources/LightningStrikes.mid
```
