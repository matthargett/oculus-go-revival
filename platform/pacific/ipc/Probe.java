// SPDX-License-Identifier: Apache-2.0
package org.gorevival.xr14.ipc;

import android.app.Activity;
import android.content.*;
import android.os.*;
import android.util.Log;
import java.io.IOException;

public final class Probe extends Activity implements ServiceConnection {
    static final String TAG="PacificIPC";
    static { System.loadLibrary("pair"); }
    private static native long socketPair();
    static native boolean gpu(int socket, boolean producer);
    private boolean bound,started;

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        bound=bindService(new Intent(this,Receiver.class),this,BIND_AUTO_CREATE);
        if (!bound) { Log.e(TAG,"FAIL bind"); finish(); }
    }

    @Override public void onServiceConnected(ComponentName component,final IBinder service) {
        if (started) return;
        started=true;
        new Thread(new Runnable() {
            @Override public void run() {
                boolean ok=false;
                try {
                    long sockets=socketPair();
                    if (sockets<0) throw new IOException("socketpair");
                    try (ParcelFileDescriptor local=ParcelFileDescriptor.adoptFd((int)sockets);
                         ParcelFileDescriptor remote=ParcelFileDescriptor.adoptFd((int)(sockets>>>32))) {
                        Parcel in=Parcel.obtain(), out=Parcel.obtain();
                        try {
                            remote.writeToParcel(in,0);
                            if (!service.transact(IBinder.FIRST_CALL_TRANSACTION,in,out,0))
                                throw new IOException("transaction");
                            out.readException();
                            int pid=out.readInt();
                            if (pid<=0 || pid==android.os.Process.myPid())
                                throw new IOException("expected a different PID");
                            Log.i(TAG,"producer="+android.os.Process.myPid()+" receiver="+pid);
                        } finally { in.recycle(); out.recycle(); }
                        remote.close();
                        ok=gpu(local.getFd(),true);
                    }
                } catch (Exception ex) { Log.e(TAG,"exchange",ex); }
                Log.i(TAG,ok?"PASS stereo IPC":"FAIL stereo IPC");
                finish();
            }
        },"producer").start();
    }

    @Override public void onServiceDisconnected(ComponentName component) {
        Log.e(TAG,"receiver disconnected");
    }

    @Override public void onDestroy() {
        if (bound) unbindService(this);
        super.onDestroy();
    }
}
