#!/bin/bash
# 不需硬體的錄影：用 FM-1 的編譯設定，在電腦上算出介面與聲音（不是模擬硬體）。
#   fm1-custom/tools/record.sh SONG.krs SECONDS OUT.mp4
# 需要 gcc、ffmpeg，且先跑過一次 platforms/fm1hw/build.sh（產生 build/fm1/gen）。
set -e
SONG="$(realpath "$1")"; SEC="$2"; OUT="$(realpath -m "$3")"
cd "$(dirname "$0")/../.."; ROOT="$PWD"; T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
D="$(python3 -I tools/kbuild.py fm1 defines)"
S="$(python3 -I tools/kbuild.py fm1 sources | tr ' ' '\n' | grep -v fm1_rt.c)"
I="-Isrc -Isrc/ui -Ithird_party/pendel-dsp -Ibuild/fm1/gen -Isdk"
O=""
for p in epiano acid ensemble vector; do
    gcc -O2 -w $D $I -Iextern/fune-plugins/$p -Dkreisel_plugin=kplug_$p -c extern/fune-plugins/$p/$p.c -o "$T/$p.o"; O="$O $T/$p.o"
done
gcc -O2 -w $D $I fm1-custom/tools/rec.c $S platforms/fm1hw/fm1_official.c $O -lm -o "$T/rec"
cd "$T"; ./rec "$SONG" "$SEC"
ffmpeg -v error -y -f rawvideo -pix_fmt rgb24 -s 240x240 -r 30 -i v.raw -f s16le -ar 44100 -ac 2 -i a.raw \
    -vf "scale=960:960:flags=neighbor,format=yuv420p" -c:v libx264 -crf 18 -c:a aac -b:a 192k -movflags +faststart "$OUT"
