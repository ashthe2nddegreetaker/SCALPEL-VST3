# SCALPEL: auto surgical vocal EQ (VST3), version 1.0

This zip holds the full source code. It does NOT hold a ready Windows or Mac
plugin: those have to be compiled on Windows / macOS. `linux/SCALPEL.vst3` is a
compiled build for Linux only.

## Get your Windows and Mac VST3 (free, no coding)
1. Make a free account on github.com and create a new repository.
2. Unzip this file. In the repository choose "uploading an existing file", drag
   in everything inside the SCALPEL folder, and commit.
3. Open the Actions tab. "Build VST3" should be running (allow several minutes).
   If nothing is there, the hidden `.github` folder was not uploaded: choose
   Add file > Create new file, name it `.github/workflows/build.yml`, paste in
   the contents of that file from the zip, and commit.
4. Open the finished run and download SCALPEL-Windows or SCALPEL-macOS.

Or on a Windows PC with Visual Studio 2022, CMake and Git: run build_windows.bat.

## Install
Copy the whole `SCALPEL.vst3` item to
- Windows: C:\Program Files\Common Files\VST3
- macOS:   /Library/Audio/Plug-Ins/VST3
Then rescan plugins in your DAW. The Mac build is not notarised; if macOS blocks
it, run: xattr -dr com.apple.quarantine /Library/Audio/Plug-Ins/VST3/SCALPEL.vst3

## Use
Put it first on the vocal, before your compressor. Play the loudest, busiest part.
- AUTO: cuts only while a problem is sticking out, then lets go.
- MANUAL: starts from what auto found. Drag the dots or use the sliders.
- Red light (manual only): one cut over 6 dB, over 18 dB in total, high pass above
  150 Hz, or low pass below 10 kHz.
- Level match: keeps loudness close, so quieter does not fool you into "better".
- Hear removed: only what is being taken out. If you hear words clearly, ease off.
- Solo area: listen to one problem range.
- Slopes: 12, 24, 48 dB/oct and Brickwall (96 dB/oct).

## Limits
Detection is signal analysis (it compares each area with its neighbours), not a
trained AI model. It has been tested with test tones and noise, not real vocals,
and not inside a DAW. Start with Intensity at 100% and trust your ears.

Built with JUCE (https://juce.com), which is AGPLv3 or commercial licence. Check
its terms before you sell or share the plugin.
