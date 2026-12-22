// SPDX-License-Identifier: MIT
package org.freedesktop.monado.ipc;

import android.app.Service;
import android.content.Intent;
import android.os.IBinder;

/** Bound, guest-only service. Android owns its lifetime with the IPC clients. */
public final class MonadoService extends Service {
    private MonadoImpl binder;

    @Override public void onCreate() {
        super.onCreate();
        binder = new MonadoImpl(this);
    }

    @Override public IBinder onBind(Intent intent) {
        return binder;
    }

    @Override public void onDestroy() {
        binder.shutdown();
        super.onDestroy();
    }
}
