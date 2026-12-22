// SPDX-License-Identifier: Apache-2.0
package org.gorevival.xr14.ipc;

import android.app.Activity;
import android.content.*;
import android.content.pm.PackageManager;
import android.os.*;
import android.util.Log;
import java.io.IOException;

public final class Probe extends Activity implements ServiceConnection {
    static final String TAG="PacificIPC";
    static { System.loadLibrary("pair"); }
    private static native long socketPair();
    static native boolean gpu(int socket, boolean producer);
    private boolean bound,started;
    private int expected;
    static final String CLIENT="org.gorevival.xr14.ipc.client";
    static final String SERVICE="org.gorevival.xr14.ipc.service";

    // Both endpoints must be explicitly visible, have the expected package
    // name and signing identity, and run under different application UIDs.
    static int peerUid(Context owner,String peer) {
        PackageManager pm=owner.getPackageManager();
        try {
            int uid=pm.getApplicationInfo(peer,0).uid;
            if (uid>=10000 && uid!=android.os.Process.myUid() &&
                    pm.checkSignatures(owner.getPackageName(),peer)==PackageManager.SIGNATURE_MATCH)
                return uid;
        } catch (PackageManager.NameNotFoundException ex) {
            throw new SecurityException("peer not installed",ex);
        }
        throw new SecurityException("unexpected peer");
    }

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        Intent target=new Intent(this,Receiver.class);
        expected=android.os.Process.myUid();
        if (CLIENT.equals(getPackageName())) {
            try { expected=peerUid(this,SERVICE); }
            catch (SecurityException e) { Log.e(TAG,"FAIL peer",e); finish(); return; }
            target.setClassName(SERVICE,Receiver.class.getName());
            target.addFlags(Intent.FLAG_INCLUDE_STOPPED_PACKAGES);
        }
        bound=bindService(target,this,BIND_AUTO_CREATE);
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
                            if (out.readInt()!=expected) throw new SecurityException("unexpected receiver UID");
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
