#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -eu
input=${1:?Pass the local CC BY 3.0 Sunflower stereo top/bottom 1080p30 source}
[ "$(shasum -a 256 "$input" | cut -d' ' -f1)" = dc3d4c3284c2911c26a17885436f6290c55e2d95f669fdd863a8a7721a015580 ] || { echo 'unexpected source' >&2; exit 1; }
ff=${FFMPEG:-ffmpeg}
mkdir -p assets
"$ff" -hide_banner -loglevel error -y -ss 60 -t 6 -i "$input" \
  -filter_complex '[0:v]split[l][r];[l]crop=1920:1080:0:0,scale=320:180:flags=lanczos,pad=384:216:32:18[L];[r]crop=1920:1080:0:1080,scale=320:180:flags=lanczos,pad=384:216:32:18[R];[L][R]hstack,setsar=1[v]' \
  -map '[v]' -map 0:a:0 -c:v libx265 -preset fast -crf 21 -pix_fmt yuv420p -tag:v hvc1 \
  -x265-params 'pools=2:frame-threads=1:bframes=0:keyint=30:log-level=error' -c:a aac -ac 2 -ar 48000 -b:a 96k \
  -metadata title='Big Buck Bunny • Sunflower stereo, 60–66 s' \
  -metadata artist='Blender Foundation 2008, Janus Bager Kristensen 2013' \
  -metadata comment='CC BY 3.0 https://creativecommons.org/licenses/by/3.0/ http://bbb3d.renderfarming.net/ • resized top/bottom to padded full SBS, transcoded HEVC/AAC' \
  -movflags +faststart assets/cinema.mp4
