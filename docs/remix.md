# Remix Sugarat Live

Build the original [1.7.2 application](../README.md#build-your-own) once before changing it. Start a branch with `git switch -c my-companion` if you checked out the release tag. The device connects directly to the voice service. There is no desktop bridge to run.

## A first change in five minutes

1. Edit the personality description in [luma_live.c](../firmware/main/apps/luma_live.c). Keep the JSON string valid. For example, ask Luma to tell very short stories and end with one question. Leave conversation language open to the speaker.
2. Change the display name in [CMakeLists.txt](../firmware/CMakeLists.txt). Check the phone page in [key_setup.html](../firmware/main/key_setup.html) and update any name-dependent assertions in the tests.
3. Run `sh tests/run.sh` and rebuild with `idf.py -C firmware build`. Test the menu, a conversation and a return to the launcher on your own badge.

**Sharing a separate app.** Change the CMake project ID and display name, review storage namespaces, and update the ID checks, expected filenames and tests in the cover tools. Give your fork its own version in [version.txt](../firmware/version.txt). Regenerate the cover before sharing. Check the launcher preview for accidental replacements.

## Follow the code

All paths below are relative to [firmware/main/apps](../firmware/main/apps/).

| What to change | Start here |
| --- | --- |
| Portrait placement, drawing, menu and swipe targets | `ui_helloapp.c`, `luma_gesture.h`, `luma_rim.h` |
| Head strokes, shake detection and cooldowns | `luma_interact.h`, `luma_sensor.c` |
| Conversation expressions, blending and timing | `luma_moods.h`, `luma_motion.h`, `luma_expression.h` |
| Session events, voice and transport | `luma_live.c`, `luma_ws.c` |
| Speaker, mic and local sounds | `luma_audio.c`, `luma_fx.h` |
| Captions and scroll behavior | `luma_caption.c`, `luma_caption_ui.c` |
| Local key setup and input validation | `luma_setup.c`, `luma_form.c` |

## Change the artwork or sounds

The embedded resources are checked in. Only regenerate assets you edit. Run the commands from the repository root.

- **Portrait.** Start with the [transparent 2 × 2 atlas](../artwork/Luma.png). Keep the 1254 × 1254 RGBA format and align the faces across frames. Review the crop and feature coordinates in [the packer](../artwork/pack.mjs). Run `node artwork/pack.mjs` and `node artwork/launcher-cover.mjs`, then inspect [the tiles](../artwork/Luma-tiles.png) and [cover](../artwork/Luma-icon.png). Use the PNG for the community listing. The raw cover data belongs to the launcher.
- **Audio.** With Python 3 and FFmpeg available, adjust the cuts in [the reaction packer](../artwork/reactions/pack.py) and run `python3 artwork/reactions/pack.py`. Listen to the results at low volume first.
- **Captions.** The bitmap covers a subset of Unicode. Review the glyph ranges and flash cost in [the font packer](../artwork/captions/pack.mjs) before running `node artwork/captions/pack.mjs`.
- **Layout.** Run `node tests/portrait-layout.mjs --launch` and `node tests/portrait-layout.mjs --settings` to regenerate the README previews. The sample QR contains no pairing credentials.

## Check a build

Use the checks in the [README](../README.md#build-your-own). The host tests use synthetic input and mocked services. They cannot measure display refresh, motion sensitivity or speaker levels. On a badge, test touch and motion before connecting, then try captions, both mute controls, switching languages and ending a call. Exit and relaunch the app. Keep personal keys, pairing QR screenshots, device dumps and private conversation logs out of bug reports.

## Credits

- The firmware derives from the [Sugarat hardware kit](https://github.com/deotamade/sugarat-hardware-kit) and SDGOODS platform. See [NOTICE](../NOTICE), [upstream terms](../firmware/LICENSING.md) and [trademark notes](../firmware/TRADEMARK.md).
- LVGL 8.3.11 and its adapted patches use the [MIT license](../firmware/components/lvgl/LICENCE.txt). The [Wi-Fi component](../firmware/components/sugarat_wifi/LICENSE) carries its own license. JPEG encoder by Larry Bank, Apache 2.0.
- The badge fonts derive from Noto Sans SC and Source Han Sans under [SIL OFL 1.1](../firmware/components/sdgoods_board/fonts/OFL.txt). The caption subset derives from [GNU Unifont 16.0.04](../artwork/captions/NOTICE.txt) under [SIL OFL 1.1](../artwork/captions/OFL-1.1.txt).
- Four nonverbal reactions were trimmed, pitch-adjusted and faded from [Anime Magical Girl Voice by mvVoiceActing](https://freesound.org/people/mvVoiceActing/sounds/238641/) under [CC0](https://creativecommons.org/publicdomain/zero/1.0/). These recordings are separate from live speech.
- Luma’s original atlas was generated for this project. The portrait and launcher icon are derived from that atlas.
