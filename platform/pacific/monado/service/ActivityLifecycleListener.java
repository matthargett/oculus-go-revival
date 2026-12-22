// Copyright 2020, Collabora, Ltd.
// SPDX-License-Identifier: BSL-1.0
// Java translation of Monado's auxiliary ActivityLifecycleListener.kt.
package org.freedesktop.monado.auxiliary;

import android.app.Activity;
import android.app.Application;
import android.os.Bundle;

public final class ActivityLifecycleListener implements Application.ActivityLifecycleCallbacks {
    private final long ptr;
    public ActivityLifecycleListener(long ptr) { this.ptr = ptr; }
    public void registerCallback(Activity a) { a.getApplication().registerActivityLifecycleCallbacks(this); }
    public void unregisterCallback(Activity a) { a.getApplication().unregisterActivityLifecycleCallbacks(this); }
    public void onActivityCreated(Activity a, Bundle b) { nativeOnActivityCreated(ptr, a); }
    private native void nativeOnActivityCreated(long ptr, Activity a);
    public void onActivityStarted(Activity a) { nativeOnActivityStarted(ptr, a); }
    private native void nativeOnActivityStarted(long ptr, Activity a);
    public void onActivityResumed(Activity a) { nativeOnActivityResumed(ptr, a); }
    private native void nativeOnActivityResumed(long ptr, Activity a);
    public void onActivityPaused(Activity a) { nativeOnActivityPaused(ptr, a); }
    private native void nativeOnActivityPaused(long ptr, Activity a);
    public void onActivityStopped(Activity a) { nativeOnActivityStopped(ptr, a); }
    private native void nativeOnActivityStopped(long ptr, Activity a);
    public void onActivitySaveInstanceState(Activity a, Bundle b) { nativeOnActivitySaveInstanceState(ptr, a); }
    private native void nativeOnActivitySaveInstanceState(long ptr, Activity a);
    public void onActivityDestroyed(Activity a) { nativeOnActivityDestroyed(ptr, a); }
    private native void nativeOnActivityDestroyed(long ptr, Activity a);
}
