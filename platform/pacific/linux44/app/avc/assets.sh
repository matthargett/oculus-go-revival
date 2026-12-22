#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Use a private output directory. All sample media stays outside the repo.
set -euo pipefail
out=$1/assets
archive=$2
everest=$3
sloths=$4
bunny=$5
ff=${FFMPEG:-ffmpeg}
mkdir -p "$out"
[[ $(shasum -a 256 "$archive" | cut -d' ' -f1) == c615cc92b333e7e9c6411c99d1a25ec8395b872723ddeb8b06a5a169658a3429 ]]
[[ $(shasum -a 256 "$everest" | cut -d' ' -f1) == 54d97438dec4b966dc7c81b3099bafd1f06f32f41b7f47deff0ce9900e8697ae ]]
unzip -p "$archive" '*media/video/bbb-sunflower-540p2-1min.webm' > "$out/bbb.webm"
head -c 4194304 "$sloths" > "$out/sloths-prefix.mp4"
[[ $(shasum -a 256 "$out/sloths-prefix.mp4" | cut -d' ' -f1) == 0f25be916ff0a0c04ac9fca2dda8950b50568ef7cfe7372df66d293bf4ab101b ]]
# Remux controls retain the original AVC and AAC payloads.
"$ff" -nostdin -v error -i "$out/sloths-prefix.mp4" -map 0:v:0 -map 0:a:0 \
  -t 0.30 -c copy -movflags +faststart "$out/sloths-copy.mp4"
"$ff" -nostdin -v error -ss 42 -i "$bunny" -map 0:v:0 -map 0:a:0 \
  -t 0.65 -c copy -avoid_negative_ts make_zero -movflags +faststart "$out/bunny-copy.mp4"
# This is the only re-encoded control, made from one eye of Everest.
"$ff" -nostdin -v error -threads 2 -filter_threads 2 -i "$everest" -map 0:v:0 -map 0:a:0 \
  -t 0.45 -vf 'crop=4300:2150:0:0,scale=1920:960' -pix_fmt yuv420p -c:v libx264 \
  -profile:v main -threads 2 -preset veryfast -crf 20 -c:a copy -movflags +faststart "$out/mono-control.mp4"
