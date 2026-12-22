#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Dry-run against pinned Blink files and exercise the edited method bodies with test doubles.

Pass the pristine Chromium source directory. No build tree or network required.
The real Blink scheduler gtests in the patch still need a Chromium build.
"""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile

here = Path(__file__).resolve().parent


def between(body, begin, end):
    assert body.count(begin) == 1, begin
    start = body.index(begin)
    return body[start:body.index(end, start)]


def check(root, work):
    for row in (here/'foreground.sha256').read_text().splitlines():
        expected, name = row.split()
        data = (root/name).read_bytes()
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError('unexpected Chromium input '+name)
        dest = work/name
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
    subprocess.run(['patch', '-s', '-p1', '-f', '-F', '0'], cwd=work, check=True,
                   input=(here/'foreground.patch').read_bytes())
    src = work/'third_party/blink/renderer'
    xr = src/'modules/xr'
    impl = (src/'platform/scheduler/main_thread/page_scheduler_impl.cc').read_text()
    session = (xr/'xr_session.cc').read_text()
    system = (xr/'xr_system.cc').read_text()
    provider = (xr/'xr_frame_provider.cc').read_text()
    assert 'UpdateVisibilityState();' in between(session, 'XRSession::XRSession(', '\n}')
    assert 'Dispose(DisposeType::kContextDestroyed)' in between(system, 'void XRSystem::ContextDestroyed()', '\n}')
    assert 'frame_provider_->Dispose()' in between(system, 'void XRSystem::Dispose(', '\n}')
    assert 'immersive_session_->ForceEnd(' in between(provider, 'void XRFrameProvider::Dispose()', '\n}')
    assert 'visible_webxr_sessions_' not in between(impl, 'void PageSchedulerImpl::SetPageFrozen(', '\n}')
    assert 'if (ended_)' in between(session, 'void XRSession::UpdateVisibilityState()', '\n}')
    methods = between(impl, 'base::ScopedClosureRunner PageSchedulerImpl::AcquireVisibleWebXRSession()',
                      'void PageSchedulerImpl::SetPageFrozen(bool frozen)')
    gate = between(impl, '  if (visible_webxr_sessions_) {', '  // Only ordinary pages can be frozen.')
    expiry = between(impl, 'std::max({page_visibility_changed_time_', ';')
    visibility = between(session, '  if (!immersive() || state != XRVisibilityState::VISIBLE) {',
                         '  if (visibility_state_ != state) {')
    end = between(session, '  ended_ = true;\n  // Also reached', '  pending_frame_ = false;')
    fixture = (here/'foreground_fixture.cc').read_text()
    for tag, text in [('METHODS',methods), ('GATE',gate), ('EXPIRY',expiry),
                      ('VISIBILITY',visibility), ('END',end)]:
        assert fixture.count('// '+tag) == 1
        fixture = fixture.replace('// '+tag, text)
    (work/'probe.cc').write_text(fixture)
    subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    'probe.cc', '-o', 'probe'], cwd=work, check=True)
    subprocess.run([str(work/'probe')], cwd=work, check=True)
    print('Pinned patch, context disposal and mock lifetime checks passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('chromium', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as name:
        check(args.chromium, Path(name))
