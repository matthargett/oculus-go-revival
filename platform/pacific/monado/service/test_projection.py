#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the patched space transform with a scalar translation and a counting tracker."""
import os
from pathlib import Path
import subprocess
import tempfile

STUB = r"""
#include <stdbool.h>
#include <stdint.h>
#include <assert.h>
#include <stddef.h>
#define XRT_SPACE_RELATION_ZERO {0}
#define GET_STATIC_XDEV_BY_ROLE(sys, name) (sys)
#define XR_SUCCESS 0
#define OXR_SPACE_TYPE_REFERENCE_VIEW 1
typedef int XrResult;
struct xrt_pose { int orientation, x; };
struct xrt_space_relation { int relation_flags; struct xrt_pose pose; };
struct xrt_relation_chain { int x; };
struct xrt_device { int calls, error, flags; };
struct oxr_session { struct xrt_device *sys; };
struct oxr_logger { int unused; };
struct oxr_space { int space_type; struct xrt_pose pose; };
static bool math_quat_validate(int *q) { return *q == 1; }
static void math_quat_normalize(int *q) { *q = 1; }
static void m_relation_chain_push_pose(struct xrt_relation_chain *c, struct xrt_pose *p) { c->x += p->x; }
#define m_relation_chain_push_pose_if_not_identity m_relation_chain_push_pose
static void m_relation_chain_push_inverted_relation(struct xrt_relation_chain *c,
                                                     struct xrt_space_relation *r) { c->x -= r->pose.x; }
static void m_relation_chain_resolve(struct xrt_relation_chain *c, struct xrt_space_relation *r)
{ r->pose.x = c->x; r->pose.orientation = 1; }
static int oxr_space_locate_device(struct oxr_logger *log, struct xrt_device *d,
                                   struct oxr_space *s, uint64_t t, struct xrt_space_relation *r)
{
    assert(log && s);
    d->calls++;
    r->pose.x = (int)t;
    r->relation_flags = d->flags;
    return d->error;
}
"""
TEST = r"""
int main(void)
{
    struct xrt_device d = {.flags=1};
    struct oxr_session sess = {&d};
    struct oxr_logger log = {0};
    struct oxr_space space = {0};
    struct xrt_pose eye[] = {{1,-2},{1,2}}, pose[2];
    struct xrt_space_relation relation = {0};
    for (int i=0; i<2; ++i) {
        assert(handle_space(&log, &sess, &space, &eye[i], 10, &relation, &pose[i]));
    }
    assert(d.calls == 1 && pose[0].x == -12 && pose[1].x == -8);
    assert(handle_space(&log, &sess, &space, eye, 20, NULL, pose));
    assert(d.calls == 2 && pose[0].x == -22);
    relation.relation_flags = 0;
    d.flags = 0;
    assert(!handle_space(&log, &sess, &space, eye, 21, &relation, pose));
    d.flags = 1;
    d.error = -1;
    assert(!handle_space(&log, &sess, &space, eye, 22, &relation, pose));
    assert(d.calls == 4 && !relation.relation_flags);
    space.space_type = OXR_SPACE_TYPE_REFERENCE_VIEW;
    assert(handle_space(&log, &sess, &space, eye, 23, &relation, pose));
    assert(d.calls == 4 && pose[0].x == -2);
}
"""

if __name__ == '__main__':
    here = Path(__file__).resolve().parent
    name = 'src/xrt/state_trackers/oxr/oxr_session_frame_end.c'
    pin = '1f117617d2589fe9d6e163f94cca8df5a3df3edd'
    with tempfile.TemporaryDirectory() as d:
        target = Path(d) / name
        target.parent.mkdir(parents=True)
        target.write_bytes(subprocess.check_output(['git', '-C', os.environ['MONADO'], 'show', pin+':'+name]))
        subprocess.run(['git', 'apply', '--unidiff-zero', here / 'projection.patch'], cwd=d, check=True)
        text = target.read_text()
        start = text.index('static bool\nhandle_space(')
        fn = text[start:text.index('\n}', start)+2]
        assert text.count('oxr_timestamp, &common, &pose[i]') == 1
        exe = Path(d) / 'test'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-x', 'c', '-', '-o', exe],
                       input='\n'.join((STUB, fn, TEST)), text=True, check=True)
        subprocess.run([exe], check=True)
