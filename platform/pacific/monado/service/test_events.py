#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile the real client and server poll functions with scripted event queues."""
import os
from pathlib import Path
import subprocess
import tempfile

STUBS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#define XRT_SUCCESS 0
#define XRT_APP_SYSTEM_EVENT_NONE 0
#define XRT_SESSION_EVENT_NONE 0
#define __android_log_print(...) ((void)actual)
#define IPC_CHK_AND_RET(conn, ret, msg) if (ret) return (ret)
#define IPC_CHK_ALWAYS_RET(conn, ret, msg) return (ret)
typedef int xrt_result_t;
struct xrt_app_system_event { int type; };
union xrt_session_event { int type; };
struct ipc_client_state { int xs; };
struct ipc_connection {
    int mutex;
    struct { bool enabled, pending; uint32_t generation, consumed, actual;
             union xrt_session_event event; } pacific_poll;
};
struct ipc_client_session { struct ipc_connection *ipc_c; };
struct ipc_client_app_system { struct ipc_connection *ipc_c; uint32_t id; };
#define xrt_app_system ipc_client_app_system
#define xrt_session ipc_client_session
#define ipc_client_app_system(x) (x)
#define ipc_session(x) (x)

static int apps, sessions, calls, fail;
static void os_mutex_lock(int *m) { assert(!(*m)++); }
static void os_mutex_unlock(int *m) { assert(!--(*m)); }
static struct ipc_client_state client = {1};
static int ipc_handle_app_system_poll_events(volatile struct ipc_client_state *s, unsigned id,
                                             struct xrt_app_system_event *a)
{ assert(s && id == 7); a->type = apps; if (apps) apps--; return fail; }
static int ipc_handle_session_poll_events(volatile struct ipc_client_state *s, union xrt_session_event *e)
{ assert(s && s->xs); e->type = sessions; if (sessions) sessions--; return 0; }
static int ipc_call_app_system_poll_events(struct ipc_connection *c, unsigned id, struct xrt_app_system_event *a)
{ assert(!c->mutex); calls++; return ipc_handle_app_system_poll_events(&client,id,a); }
static int ipc_call_session_poll_events(struct ipc_connection *c, union xrt_session_event *e)
{ assert(!c->mutex); calls++; return ipc_handle_session_poll_events(&client,e); }
"""
ROUTE = r"""
static int ipc_call_pacific_poll(struct ipc_connection *c, unsigned id, struct xrt_app_system_event *a,
                                 union xrt_session_event *e, uint32_t *polled)
{ assert(!c->mutex); calls++; return ipc_handle_pacific_poll(&client,id,a,e,polled); }
"""
CHECK = r"""
int main(void)
{
    struct ipc_connection c = {0};
    struct ipc_client_app_system app = {&c, 7};
    struct ipc_client_session sess = {&c};
    struct xrt_app_system_event a;
    union xrt_session_event e;
    #define APP() app_system_poll_events(&app, &a)
    #define SESSION() ipc_client_session_poll_events(&sess, &e)
    assert(!APP() && !SESSION() && calls == 2);
    c.pacific_poll.enabled = true;
    assert(!APP() && !SESSION() && calls == 3);
    apps = 2; sessions = 3;
    assert(!APP() && a.type == 2 && sessions == 3);
    assert(!APP() && a.type == 1 && sessions == 3);
    assert(!APP() && !a.type && sessions == 2);
    assert(!SESSION() && e.type == 3 && calls == 6);
    assert(!SESSION() && e.type == 2 && calls == 7);
    assert(!SESSION() && e.type == 1 && calls == 8);
    assert(!SESSION() && !e.type && calls == 9);
    assert(!APP()); /* previous empty session response must expire */
    sessions = 2;
    assert(!APP() && !APP()); /* A real event must survive an interrupted poll. */
    assert(!SESSION() && e.type == 2 && sessions == 1);
    fail = -7;
    assert(APP() == -7 && sessions == 1);
    fail = 0;
    client.xs = 0;
    assert(!APP() && !c.pacific_poll.pending);
    client.xs = 1;
    assert(!APP() && !SESSION() && e.type == 1);
    assert(c.pacific_poll.actual == 3 && !c.mutex);
}
"""

if __name__ == '__main__':
    here = Path(__file__).resolve().parent
    pin = '1f117617d2589fe9d6e163f94cca8df5a3df3edd'
    with tempfile.TemporaryDirectory() as d:
        root = Path(d) / 'src/xrt/ipc'
        functions = [('server/ipc_server_handler_app_policy.c', 'ipc_handle_pacific_poll'),
                     ('client/ipc_client_app_policy.c', 'app_system_poll_events'),
                     ('client/ipc_client_session.c', 'ipc_client_session_poll_events')]
        patches = ['git', 'apply', '--unidiff-zero']
        for name, _ in functions:
            path = root / name
            path.parent.mkdir(exist_ok=True, parents=True)
            rel = path.relative_to(d)
            path.write_bytes(subprocess.check_output(['git', '-C', os.environ['MONADO'], 'show', f'{pin}:{rel}']))
            patches.append('--include=' + str(rel))
        subprocess.run([*patches, here / 'events.patch'], cwd=d, check=True)
        parts = [STUBS]
        for name, fn in functions:
            source = (root / name).read_text()
            pos = source.index('\n' + fn + '(')
            start = source.rindex('\n', 0, pos)
            parts.append(source[start:source.index('\n}', pos)+2])
            if len(parts) == 2:
                parts.append(ROUTE)
        exe = Path(d) / 'test'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-x', 'c', '-', '-o', exe],
                       input='\n'.join([*parts, CHECK]), text=True, check=True)
        subprocess.run([exe], check=True)
