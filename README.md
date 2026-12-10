# Fallout for Android

An unofficial "native" Android port of the PC versions of *Fallout: New Vegas* and *Fallout 3*. It should run on any arm64 phone with Vulkan 1.1 and is tested on a Snapdragon device with an Adreno 610 GPU (Retroid Pocket Duo Lite, if anyone is curious).

This project contains no code from any other port and was developed entirely from scratch (well, mostly - it's based on my [Oblivion](https://github.com/ttom795/Oblivion_Android) and [Skyrim](https://github.com/ttom795/Skyrim_Android) ports).

This repository contains no game code or data. You need your own copy of the PC games, which are used as a basis for the recompilation.

Discord: http://discord.gg/df3cK2JCqs

Youtube link below:
<div align="center">
   <a href="https://www.youtube.com/watch?v=supT1YRPZcw">
     <img src="https://img.youtube.com/vi/supT1YRPZcw/maxresdefault.jpg" width="75%">
   </a>
</div>

### Supported versions:
* **Fallout 3:**
  * GoG v1.7.0.3
  * Steam v1.7.0.4 - patched by the [Fallout Anniversary Patcher](https://www.nexusmods.com/fallout3/mods/24913)
* **Fallout: New Vegas:**
  * Steam v1.4.0.525 - ROW/Non-PCR version
  * Steam v1.4.0.525a
  * GOG v1.4.0.525a - DRM-free, already 4 GB patched (build from that exe; untested)
  * Epic Games v1.4.0.1338 - patched by the [Epic Games Patcher](https://www.nexusmods.com/newvegas/mods/81281)

## Build
**Windows:** run `build_windows_falloutnv.bat C:\path\to\FalloutNVFolder`. It does steps 2 to 4 below with `tools/regen_gen_falloutnv.py`, with no WSL needed. Set `ANDROID_HOME` first. The script downloads a portable JDK 17 into `.jdk` if it isn't there. **Linux/macOS:** run `python3 tools/regen_gen_falloutnv.py GAME`, then step 4.

1. Put these in one folder, `GAME`: `FalloutNV.exe`, `d3dx9_38.dll` (32-bit, from the DirectX June 2010 redist), `binkw32.dll`, `libvorbis.dll` and `libvorbisfile.dll`. The last three come with the game. The Steam `FalloutNV.exe` (1.4.0.525 or 1.4.0.525a) works as it is: its Steam wrapper is removed automatically.
2. `pip install capstone==5.0.9 pefile==2024.8.26 cryptography`, then `python3 tools/regen_gen_falloutnv.py GAME`. If the exe is the Steam one, this first decrypts it into `analysis/FalloutNV.unpacked.exe` (`tools/steamstub_unpack.py`). It then recompiles the exe and the four DLLs into `gen/`. This takes about 20 minutes.
3. `python3 tools/check_imports.py GAME/FalloutNV.exe GAME/d3dx9_38.dll GAME/binkw32.dll GAME/libvorbis.dll GAME/libvorbisfile.dll`. Anything it lists has no shim. The libvorbisfile and libvorbis names it lists are fine, because those DLLs are recompiled too, and so are the msvcrt C++ names (`??2@YAPAXI@Z` and the like) listed for d3dx9_38.
4. `cd android && ./gradlew assembleDebug -Pgame=falloutnv -PndkVersion=29.0.14206865`. This needs JDK 17, SDK 34, CMake 3.22.1 and NDK r27+. The APK is `android/app/build/outputs/apk/debug/app-debug.apk`.
5. Copy the whole Fallout: New Vegas folder (with `Data/` and the DLLs above) to the phone, outside `Android/data`, then choose it in the app.

`-Pgame=falloutnv` builds `com.tj.fallout`.

The app checks the exe's SHA-1. It accepts the Steam `FalloutNV.exe` 1.4.0.525 (`d068f394521a67c6e74fe572f59bd1be71e855f3`) and the same exe with the wrapper removed (`6c5dcb6173c8509272f83bacfb5b11b664e00012`). It also accepts the exe that `gen/` was recompiled from: the regen script writes its SHA-1s to `gen/EXE_SHA1` and the build reads them, so 1.4.0.525a or a DRM-free exe just needs `gen/` regenerated from it. You can also pass extra SHA-1s with `-PexeSha=sha1,sha1`. If a Steam build isn't in the SteamStub table (1.4.0.525a, say), `tools/steamstub_unpack.py` finds its decryption offsets and writes them to `gen/steamstub_extra.h`, which the phone-side decryptor uses. Similar steps for Fallout 3, though it only accepts 1.7.0.4 from Steam for building.

## Known gaps
- **Expect crashes.** `port/log.txt` lists imports with no shim and any `rt_unimpl` trap.
- No game-specific hooks yet. The game's own code runs unchanged, apart from what the Win32 shims do.
- The game is told it has an NVIDIA GeForce, as in Fallout 3, because it picks its shaders and settings from a list of PC GPUs. Write `keep`, `intel` or `amd` into `port/save/gpu_vendor.txt` to change that.
- Steam is not used. `steam_api.dll` is an offline stub, so there are no achievements or cloud saves.
- No NVSE and no 4 GB patch. A 4 GB-patched exe (like the GOG one) works only if `gen/` was recompiled from it: its SHA-1 is then accepted through `gen/EXE_SHA1`. The game still sees a 2 GB address space (`GlobalMemoryStatus` in runtime/kernel32.c), so the 4 GB flag changes nothing on the phone.

# Instructions

## Game files you need

Everything comes from your own PC install of *Fallout: New Vegas*.

| For building on PC | For playing on Android
| :------------------ | -------------------:
| FalloutNV.exe | FalloutNV.exe
| d3dx9_38.dll (32-bit) | d3dx9_38.dll (32-bit)
| binkw32.dll | binkw32.dll
| libvorbis.dll | libvorbis.dll
| libvorbisfile.dll | libvorbisfile.dll
|| Data (all .esm, .esp and .bsa files, Music, Video)
|| Fallout_default.ini

If you don't have `d3dx9_38.dll`, it's in the DirectX June 2010 redistributable (`Mar2008_d3dx9_38_x86.cab`) or `C:/Windows/SysWOW64`.

## Installing

1. **Install the APK.** Copy it to the phone and open it, or use `adb install -r Fallout-debug.apk`.
2. **Copy the game folder** to the phone, for example `Internal storage/FalloutNV`. Keep it outside `Android/data`.
3. **Start the app**, allow file access, choose the folder, pick your options and press Play.

Settings and saves go in `<game folder>/port/save`. The app writes `FalloutPrefs.ini` there under `Documents/My Games/FalloutNV`, and the game creates `Fallout.ini` from `Fallout_default.ini` on first run.

## Legal
Fallout, Bethesda and all related names and assets belong to their respective owners. This project is not affiliated with or endorsed by them. Do not redistribute anything produced from the game or game files. Third-party code keeps its own licenses: SDL2 (zlib) in `android/app/jni/SDL2`, dxvk-native (zlib) in `android/app/jni/dxvk`.
