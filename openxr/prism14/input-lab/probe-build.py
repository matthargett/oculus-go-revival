#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Create a temporary test APK with the regular Prism compiler and scripts."""
import os,pathlib,shutil,subprocess,sys,tempfile
source=pathlib.Path(os.environ['REPO'])/'openxr'/'prism14'
dst=pathlib.Path(sys.argv[1]).resolve()
if dst.exists():
    raise FileExistsError(dst)
with tempfile.TemporaryDirectory() as d:
    build=pathlib.Path(d)/'prism14'
    # Copy only versioned runtime files from the caller's current working
    # tree, including local edits, and never mutate the original sources.
    names=subprocess.check_output(['git','ls-files','-z'],cwd=source).split(b'\0')
    for name in names:
        if not name: continue
        p=pathlib.Path(os.fsdecode(name))
        if not (source/p).is_file():continue
        (build/p).parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(source/p,build/p)
    shutil.copyfile(pathlib.Path(__file__).with_name('scene-input.py'),build/'scene-input.py')
    shutil.copyfile(pathlib.Path(__file__).with_name('gamepad-input.h'),build/'gamepad-input.h')
    clients=build/'clients.sh'
    text=clients.read_text()
    if text.count('\ncd clients\n')!=1:
        raise ValueError('Unexpected clients.sh staging directory')
    clients.write_text(text.replace('\ncd clients\n','\ncd clients\npython3 -B ../scene-input.py\n'))
    subprocess.run(['bash','clients.sh','vulkan'],cwd=build,check=True)
    shutil.copyfile(build/'prism14-full-vulkan.apk',dst)
