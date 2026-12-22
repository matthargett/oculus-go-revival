# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the same startup gate the generated Android runtime uses."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
TEST = r"""
#include <cassert>
#include <vector>
enum State {
    XR_SESSION_STATE_READY, XR_SESSION_STATE_SYNCHRONIZED,
    XR_SESSION_STATE_VISIBLE, XR_SESSION_STATE_FOCUSED, XR_SESSION_STATE_STOPPING
};
#include "session-sync.h"
struct Session {
    State state;
    bool running, exitRequested;
    std::vector<State> events;
};
void change(Session *s, State state) {
    s->events.push_back(state);
    s->state=state;
}
int main() {
    PacificSessionSync gate{};
    Session s{XR_SESSION_STATE_READY,false,false,{}};
    gate.begin();
    gate.poll(&s,true,change);
    assert(s.events.empty());
    s.running=true;
    // Polling, waiting or a failed end never announces synchronization.
    for (int i=0;i<8;++i) gate.poll(&s,true,change);
    assert(s.events.empty());
    // A valid empty end counts. Another submission before polling is fine.
    gate.complete(); gate.complete();
    gate.poll(&s,true,change);
    assert(s.events.size()==2);
    assert(s.events[0]==XR_SESSION_STATE_SYNCHRONIZED);
    assert(s.events[1]==XR_SESSION_STATE_VISIBLE);
    for (int i=0;i<8;++i) { gate.complete(); gate.poll(&s,true,change); }
    assert(s.events.size()==2);
    s.state=XR_SESSION_STATE_FOCUSED;
    gate.poll(&s,true,change);
    assert(s.events.size()==2);
    // A subsequent run has to synchronize from scratch.
    s={XR_SESSION_STATE_READY,true,false,{}};
    gate.begin();
    gate.poll(&s,true,change);
    assert(s.events.empty());
    // If exiting, leave all state changes to the exit path.
    s.exitRequested=true;
    gate.complete();
    gate.poll(&s,true,change);
    assert(s.events.empty());
    // Surface loss before a submitted frame requires a path to STOPPING,
    // without visibility or focus.
    s.exitRequested=false;
    gate.begin();
    gate.poll(&s,false,change);
    assert(s.events.size()==1 && s.state==XR_SESSION_STATE_SYNCHRONIZED);
    s.state=XR_SESSION_STATE_STOPPING;
    gate.complete();
    gate.poll(&s,true,change);
    assert(s.events.size()==1);
}
"""


class SessionSyncTest(unittest.TestCase):
    def test_lifecycle(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'check'
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-I', HERE,
                            '-O2', '-Wall', '-Wextra', '-Werror', '-x', 'c++', '-',
                            '-o', exe], input=TEST, text=True, check=True)
            subprocess.run([exe], check=True)
