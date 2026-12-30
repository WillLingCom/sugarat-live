#!/bin/sh
# Host-side tests. No badge, API credentials or network needed.
set -eu
cd "$(dirname "$0")/.."
apps=firmware/main/apps
work=$(mktemp -d "${TMPDIR:-/tmp}/sugarat-tests.XXXXXXXX")
export TMPDIR="$work"
printf 'Test binaries and temporary files: %s\n' "$work"
build_test() {
    name=$1
    shift
    cc -std=c11 -Itests/host -I"$apps" "tests/$name.c" "$@" -lm -o "$work/$name"
    "$work/$name"
}
build_test expression
build_test form "$apps/luma_form.c"
build_test caption "$apps/luma_caption.c"
node --test tests/setup.test.mjs
for harness in audio_worker volume ws; do
    node "tests/$harness.mjs"
done
node artwork/launcher-cover.mjs --check
if [ -n "${IDF_PATH:-}" ]; then
    json="$IDF_PATH/components/json/cJSON"
    tls="$IDF_PATH/components/mbedtls/mbedtls"
    build_test live "$apps/luma_live.c" "$apps/luma_caption.c" \
        -I"$json" -I"$tls/include" -I"$tls/library" \
        "$json/cJSON.c" "$tls/library/base64.c" "$tls/library/constant_time.c"
else
    echo "SKIP live protocol fixtures (activate ESP-IDF 5.5.4 to include them)"
fi
if [ -f firmware/build/LumaVoice.bin ]; then
    node tests/launcher-cover.mjs firmware/build/LumaVoice.bin
else
    echo "SKIP binary cover test (build the firmware first)"
fi
