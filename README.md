![SUGARAT Live: Powered by GPT Live — Luma on the Sugarat badge](artwork/SUGARAT%20Live%20Cover%20-%20X%20Style.png)

# SUGARAT Live

**A pocket AI voice companion for the Sugarat round badge.**

Press **Power** once and tell Luma a story. Ask a follow-up in another language, watch her expression change, then press **Power** again to hang up. GPT Live handles the conversation over Wi-Fi. The badge runs the animations, touch and motion effects locally.

[See the demo](#demo) · [Play offline](#play-without-a-network) · [Build your own](#build-your-own) · [Start a call](#start-a-call) · [Make it yours](#make-it-yours)

| TALK | PLAY | MAKE |
| --- | --- | --- |
| Converse with GPT Live over Wi-Fi and switch languages. | Touch and motion bring local reactions to the badge. | Build the firmware, run offline tests and remix Luma. |

![Luma on the round screen, from launch to conversation](artwork/Luma-expressions.png)

## Demo

See Luma respond to touch and motion, and follow a conversation with captions.

[Watch the full demo on YouTube](https://youtu.be/TgszTfCLil0)

[Download the Sugarat Live demo (MP4)](https://github.com/WillLingCom/sugarat-live/raw/refs/heads/main/artwork/Sugarat%20Live%20-%20GitHub%20demo.mp4)

### Touch and motion

![Sugarat Live touch and motion interactions](artwork/Sugarat%20Live%20-%20interaction.gif)

### Captions and language practice

![Sugarat Live captions and English practice](artwork/Sugarat%20Live%20-%20captions.gif)

### Roleplay conversation

![Luma roleplaying a conversation](artwork/SUGARAT%20Live%20-%20roleplay.gif)

## Play without a network

Try these on Luma’s portrait with the speaker on. You can [listen to all four reactions](artwork/reactions/Luma-reactions.wav) before building.

| Gesture | Reaction |
| --- | --- |
| Tap her hair | A smile and a bright squeak |
| Stroke her hair or press and hold | A relaxed giggle |
| Hold the badge securely and shake it gently back and forth | A dizzy expression and a wavering cry |
| Tap three times quickly, or shake again after a short pause | A playful pout and a huff |

During a call, speech takes priority. Luma may also react in her own words. Blinks and mouth movement run locally. Contextual expressions depend on the service returning compatible events.

## Build your own

Use a **Sugarat ESP32-S3 round badge** with a 360 × 360 display, 32 MiB flash, 8 MiB PSRAM and the Apps launcher. Activate ESP-IDF **5.5.4** with the ESP32-S3 toolchain. LVGL 8.3.11, the board support package, the launcher SDK and the packed assets are included.

```sh
git clone --branch v1.7.2 https://github.com/WillLingCom/sugarat-live.git
cd sugarat-live
idf.py -C firmware build
python3 firmware/tools/check_build.py firmware/build LumaVoice 1.7.2
```

The default target is `esp32s3`. The application image is `firmware/build/LumaVoice.bin`. **LumaVoice** is the stable project ID used by the launcher. **Sugarat Live** is the display name.

Install the application through the Sugarat launcher’s **Apps** flow. Preview the space and replacement plan first. The original 1.7.2 image needs 2.3125 MiB of contiguous space. A rebuild can differ in size. Avoid a full-device flash on a badge with a launcher. See the [Sugarat hardware kit](https://github.com/deotamade/sugarat-hardware-kit) for device-specific deployment instructions.

## Start a call

1. Save Wi-Fi in the launcher. Connect your phone to the same trusted network.
2. Swipe up from the bottom of Luma’s portrait. Open **API setup** and scan the QR code.
3. The badge uses a temporary self-signed HTTPS certificate. Compare the first 16 hexadecimal characters of the certificate’s SHA-256 fingerprint with the code above the QR. If you cannot verify the match, close the page without entering a key.
4. Use **How to get a key** on the phone and enter your own OpenAI project key with GPT Live access. Tap **Send to badge**.
5. Press **Power** to start. Try “Let’s practice ordering breakfast in French.” You can switch languages mid-conversation. Press **Power** again to finish.

**Privacy and cost.** Calls send microphone audio to OpenAI and may incur API charges. Contextual expressions can use Decisions when available. By default the key stays in memory for the session. Enabling **Remember on this badge** saves it in unencrypted flash after a successful connection. Keep keys out of source code, logs, screenshots, issues and device backups you share.

![Caption history, sample setup screen and volume controls](artwork/Sugarat-Live-settings.png)

Swipe up for **Captions**, **API setup** and **Volume**. Drag down to read earlier captions and tap **Latest** to catch up. Speaker volume affects both replies and reactions. You can mute the microphone separately during a call. Swipe right from the left edge or tap the arrow to go back.

## Make it yours

- [Remix guide](docs/remix.md) shows where to change the character, conversation style, gestures and sounds.
- [Offline tests](tests/run.sh) exercise the app without opening the microphone or connecting to a live account. From the repository root run `sh tests/run.sh` with Node.js 22.2 or later and a C compiler with sanitizer support. Activate ESP-IDF to include the session tests.
- For a separate app, choose a distinct project ID before installing your build. Reusing `LumaVoice` can replace the existing app.

## License and credits

Project code uses [Apache 2.0](LICENSE). Preserve the [notices](NOTICE) and the [upstream attribution and trademark terms](firmware/TRADEMARK.md). Third-party components and assets retain their own licenses. See [credits and asset sources](docs/remix.md#credits). This is an independent community project.
