/* SPDX-License-Identifier: GPL-2.0-only */
/* Host doubles only. Exercises the patched functions without a kernel or input device. */
#include <assert.h>
#include <errno.h>
#include <stddef.h>
struct input_dev { int flushes; };
struct file { int owner; };
struct uinput_request { int id, done, retval; };
struct uinput_device {
    int requests_lock, requests_waitq;
    struct uinput_request *requests[1];
};

static int send_status, reserve_status, waits;

static int input_ff_flush(struct input_dev *dev, struct file *file) {
    assert(file != NULL);
    dev->flushes++;
    return file->owner;
}

static void init_completion(int *state) { *state = 1; }
static void spin_lock(int *lock) { assert(*lock == 0); *lock = 1; }
static void spin_unlock(int *lock) { assert(*lock == 1); *lock = 0; }
static void wake_up(int *queue) { ++*queue; }

static int uinput_request_reserve_slot(struct uinput_device *dev, struct uinput_request *req) {
    assert(req->done == 1);
    assert(dev->requests[0] == NULL);
    if (reserve_status) return reserve_status;
    dev->requests[req->id = 0] = req;
    return 0;
}

static int uinput_request_send(struct uinput_device *dev, struct uinput_request *req) {
    assert(dev->requests[0] == req);
    if (!send_status) req->done = 2;
    return send_status;
}

static void wait_for_completion(int *state) {
    assert(*state == 2);
    ++waits;
}

/* CALLBACKS */

int main(void) {
    struct file file = {42};
    struct input_dev dev = {0};
    struct uinput_device ui = {0};
    struct uinput_request req = {.retval = -EINVAL};
    assert(uinput_dev_flush(&dev, NULL) == 0 && dev.flushes == 0);
    assert(uinput_dev_flush(&dev, &file) == 42 && dev.flushes == 1);
    reserve_status = -EINTR;
    assert(uinput_request_submit(&ui, &req) == -EINTR);
    assert(!waits && !ui.requests[0] && !ui.requests_waitq);
    reserve_status = 0;
    send_status = -ENODEV;
    assert(uinput_request_submit(&ui, &req) == -ENODEV);
    assert(!waits && !ui.requests[0] && ui.requests_waitq == 1);
    send_status = 0;
    assert(uinput_request_submit(&ui, &req) == -EINVAL);
    assert(waits == 1 && !ui.requests[0] && ui.requests_waitq == 2);
    req.retval = 0;
    assert(uinput_request_submit(&ui, &req) == 0);
    assert(waits == 2 && !ui.requests[0] && ui.requests_waitq == 3);
    assert(!ui.requests_lock);
    return 0;
}
