# StutterBack

A VST3 plugin that does a vocal **stutter** and a **reverse reverb** swell in one.

## How to use it
1. Put StutterBack on your vocal's mixer insert.
2. Press **Capture**, play the word/phrase in your DAW, press **Capture** again (max 10 s).
   Leading/trailing silence is trimmed automatically.
3. Tweak the knobs. The clip re-renders live:
   - **Stutter**: Repeats, Rate (1/4 - 1/32, synced to the host BPM), Fade In
   - **Backverb**: Size (swell length), Mix (swell level vs. the word)
   - **Output**: gain
4. **Play** to preview. The clip is `[reverse swell][stuttered word]`; the white
   "word starts" line shows where the word lands, so line that up with the beat.
5. **Drag to DAW** into a playlist/track, or **Save WAV** (24-bit stereo).

Tip: if you change the project tempo, hit Play or drag again and it re-syncs.

## Easiest: let GitHub build it for you (no compiler needed)
1. Unzip this project. On a Mac, press Cmd+Shift+. in Finder so the hidden `.github` folder is visible.
2. On github.com click **New repository** (private is fine), then **uploading an existing file**,
   drag in everything inside the `StutterBack` folder (including `.github`), and commit.
3. Open the repo's **Actions** tab. The "Build StutterBack" run starts by itself (about 10-15 min).
4. When it turns green, open the run and download **StutterBack-Windows** (or **-macOS**) under *Artifacts*.
5. Unzip it and copy the `StutterBack.vst3` into
   - Windows: `C:\Program Files\Common Files\VST3`
   - macOS: `~/Library/Audio/Plug-Ins/VST3`
   then rescan plugins in your DAW. (macOS may need: right-click > Open the first time, since it's unsigned.)

If a run fails, open it, click the red step, and send me the error text.

## Build it yourself (Windows / macOS / Linux)
Needs CMake 3.22+, Git, and a C++17 compiler (Visual Studio 2022 / Xcode / GCC).
JUCE 8.0.4 is downloaded automatically on first configure.

    cmake -B build
    cmake --build build --config Release

The VST3 is copied to your system VST3 folder after the build
(Windows: `C:\Program Files\Common Files\VST3`). Rescan plugins in your DAW.
If Windows blocks the copy, run the build once from an Administrator terminal
or copy `build/StutterBack_artefacts/Release/VST3/StutterBack.vst3` yourself.
A Standalone app is built too, which is handy for a quick test.

## Test the audio engine on its own (no JUCE needed)
    cd Tests
    g++ -std=c++17 -O2 -I../Source test_dsp.cpp -o test_dsp && ./test_dsp

## Layout
- `Source/Dsp.h`            stutter, reverse reverb, WAV writer (pure C++, unit-tested)
- `Source/PluginProcessor.*` parameters, capture, preview, export
- `Source/PluginEditor.*`    the UI
- `Tests/test_dsp.cpp`       tests for the engine

## Licence note
JUCE is AGPLv3 or commercial. Fine for personal use; if you distribute or sell
the plugin you need to comply with AGPL (open source it) or buy a JUCE licence.
