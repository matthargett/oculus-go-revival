#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build same-rate stereo references from the exact unmodified lab movie."""
import array
import hashlib
import math
import os
from pathlib import Path
import subprocess
import sys

SHA256 = '0d7ed470882a56c555737f2781cb4a72fb8f661a79d7292f86cd7e91d59853c7'
N = 640
COUNT = 12

def source(movie):
    if hashlib.sha256(movie.read_bytes()).hexdigest() != SHA256:
        raise ValueError('Use the exact six-second lab cinema.mp4 asset')
    pcm = subprocess.check_output([
        os.environ.get('FFMPEG', 'ffmpeg'), '-v', 'error', '-i', str(movie),
        '-vn', '-ar', '48000', '-ac', '2', '-f', 's16le', '-'])
    if len(pcm) != 288768 * 4:
        raise ValueError('Expected 288768 decoded stereo frames')
    samples = array.array('h', pcm)
    if sys.byteorder == 'big':
        samples.byteswap()
    return samples

def features(samples, i):
    left = samples[2*i:2*(i+N):2]
    right = samples[2*i+1:2*(i+N):2]
    a = sum(x*x for x in left)
    b = sum(x*x for x in right)
    similarity = sum(x*y for x, y in zip(left, right)) / math.sqrt(max(1, a*b))
    level = math.sqrt(min(a, b)/N)
    # Prefer audible patches with stereo separation and a distinctive sign prefix.
    prefix = left[:218:7]
    balance = 16 - abs(sum(x >= 0 for x in prefix) - 16)
    edges = sum((x >= 0) != (y >= 0) for x, y in zip(prefix, prefix[1:]))
    score = (min(1, level/200) * min(1, (1-similarity)/.3) * min(1, balance/12)
             * min(1, edges/8) * min(1, sorted(abs(x) for x in prefix)[1]/100))
    return score, i

def csv(values):
    return ','.join(map(str, values))

def generate(samples, work):
    frames = []
    for j in range(COUNT):
        score, index = max(features(samples, i)
                           for i in range(24000*j+480, 24000*(j+1)-N, 64))
        if score <= 0:
            raise ValueError('No suitable reference for patch %d' % j)
        frames.append(index)
    print('Reference frames', csv(frames))
    # Use separate methods to stay within the JVM bytecode size limit.
    with (work/'Reference.java').open('x') as f:
        print('final class Reference { static final int N=%d; static final int[] frames={%s};'
              % (N, csv(frames)), file=f)
        print('static final short[][] patterns={'+csv('part%d()'%j for j in range(COUNT))+'};', file=f)
        for j, i in enumerate(frames):
            print('static short[] part%d(){return new short[]{%s};}'
                  % (j, csv(samples[2*i:2*(i+N)])), file=f)
        print('}', file=f)

if __name__ == '__main__':
    generate(source(Path(sys.argv[1])), Path(sys.argv[2]))
