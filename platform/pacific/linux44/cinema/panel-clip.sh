#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Optional diagnostic only. Decode the private lab clip, rotate pixels into
# panel coordinates, preserve the decoded luma/chroma samples and AAC packets.
set -eu
umask 077
cd "${1:?pass a private temporary assets directory}"
test ! -e panel.mp4 && test ! -e aligned.mp4
ff=${FFMPEG:-ffmpeg}
[ -f cinema.mp4 ]
"$ff" -nostdin -hide_banner -loglevel error -y -i cinema.mp4 \
  -map 0:v:0 -map 0:a:0 -vf transpose=clock -pix_fmt yuv420p \
  -c:v libx265 -preset fast -tag:v hvc1 \
  -x265-params 'pools=2:frame-threads=1:bframes=0:keyint=30:lossless=1:log-level=error' \
  -c:a copy -metadata comment='CC BY 3.0 https://creativecommons.org/licenses/by/3.0/ http://bbb3d.renderfarming.net/ • 60–66 seconds resized from top/bottom to padded full SBS, HEVC/AAC, then transposed clockwise for the Go panel' \
  -movflags +faststart panel.mp4
hash() {
  "$ff" -nostdin -loglevel error -i "$1" "${@:2}" -f hash -hash sha256 -
}
src=$(hash cinema.mp4 -an -pix_fmt yuv420p)
dst=$(hash panel.mp4 -an -vf transpose=cclock -pix_fmt yuv420p)
[ -n "$src" ] && [ "$src" = "$dst" ] || exit 1
src=$(hash cinema.mp4 -vn -c:a copy)
dst=$(hash panel.mp4 -vn -c:a copy)
[ -n "$src" ] && [ "$src" = "$dst" ] || exit 1
"$ff" -nostdin -hide_banner -loglevel error -y -i cinema.mp4 \
  -map 0:v:0 -map 0:a:0 -vf 'transpose=clock,pad=256:768:20:0' -pix_fmt yuv420p \
  -c:v libx265 -preset fast -tag:v hvc1 \
  -x265-params 'pools=2:frame-threads=1:bframes=0:keyint=30:lossless=1:log-level=error' \
  -c:a copy -metadata comment='CC BY 3.0 https://creativecommons.org/licenses/by/3.0/ http://bbb3d.renderfarming.net/ • 60–66 seconds resized from top/bottom to padded full SBS, HEVC/AAC, then transposed clockwise and padded to a 256-pixel stride' \
  -movflags +faststart aligned.mp4
dst=$(hash aligned.mp4 -vn -c:a copy)
[ -n "$src" ] && [ "$src" = "$dst" ] || exit 1
src=$(hash cinema.mp4 -an -pix_fmt yuv420p)
dst=$(hash aligned.mp4 -an -vf 'crop=216:768:20:0,transpose=cclock' -pix_fmt yuv420p)
[ -n "$src" ] && [ "$src" = "$dst" ] || exit 1
cat >>NOTICE.txt <<'NOTE'
The optional panel layout clip also rotates that padded image 90 degrees
clockwise before lossless HEVC encoding for an orientation control.
The aligned variant adds 20 black pixels on each side after rotation.
NOTE
echo "Verified decoded video pixels after counterrotation and AAC packets"
