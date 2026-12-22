#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Private test inputs only. Do not distribute the generated APK or clips.
set -euo pipefail
cd "$(dirname "$0")"
python3 -B stage.py --verify --everest
cd build
ff=${FFMPEG:-ffmpeg}
media=$(mktemp -d media.XXXXXX)
trap 'rm -rf "$media"' EXIT
common=(-hide_banner -nostdin -y -v error -threads 3 -filter_threads 2 -i everest.mp4 -map 0:v:0 -map 0:a:0 -sn -dn -map_metadata -1 -map_chapters -1)
"$ff" "${common[@]}" -t 3 -vf scale=640:640 -threads 2 -c:v libx264 -preset veryfast -profile:v main -level:v 3.1 -pix_fmt yuv420p -c:a aac -movflags +faststart "$media/small-avc.mp4"
"$ff" "${common[@]}" -vf scale=1440:1440:flags=lanczos -c:v libvpx-vp9 -threads 4 -profile:v 0 -pix_fmt yuv420p -row-mt 1 -tile-columns 1 -deadline realtime -cpu-used 6 -g 60 -b:v 3000k -c:a libopus -b:a 128k -ar 48000 -metadata:s:v stereo_mode=top_bottom "$media/everest-vp9.webm"
"$ff" -nostdin -y -v error -i "$media/everest-vp9.webm" -t 3 -c copy -movflags +faststart "$media/small-vp9.mp4"
for input in "$media"/*; do
  "$ff" -nostdin -v error -xerror -i "$input" -frames:v 2 -f null -
done
mkdir -p media
mv "$media"/* media/
ls -lh media
