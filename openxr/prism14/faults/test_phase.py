# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
from phase import instrument

root = Path(__file__).resolve().parents[1]
for warp, file in ((True, root/'wsi.cpp'), (False,root.parent/'scene/vulkan.cpp')):
    src = file.read_text()
    output = instrument(src,warp)
    assert output.count('faults.start();') == output.count('faults.finish(') == 1
    assert output.count('faults.mark(FaultPhase::Wait)') == (2 if warp else 1)
    assert output.count('faults.mark(FaultPhase::Transition)') == (1 if warp else 2)
    assert output.index('faults.mark(FaultPhase::Submit)') < output.index('faults.finish(')
    if warp:
        assert output.index('warp::late(') < output.index('faults.mark(FaultPhase::Present)')
    else:
        assert output.index('faults.mark(FaultPhase::Draw)') < output.index('faults.mark(FaultPhase::RpEnd)')
    for bad in (src.replace('vkBeginCommandBuffer(', 'other('),src+src):
        try:
            instrument(bad,warp)
        except ValueError:
            continue
        raise AssertionError('unexpected source accepted')
