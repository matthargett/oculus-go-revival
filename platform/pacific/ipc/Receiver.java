// SPDX-License-Identifier: Apache-2.0
package org.gorevival.xr14.ipc;

import android.app.Service;
import android.content.Intent;
import android.os.*;
import android.util.Log;
import java.io.IOException;

public final class Receiver extends Service {
    private final Binder binder=new Binder() {
        @Override protected boolean onTransact(int code,Parcel in,Parcel out,int flags) throws RemoteException {
            if (code!=FIRST_CALL_TRANSACTION) return super.onTransact(code,in,out,flags);
            if (Binder.getCallingUid()!=android.os.Process.myUid()) throw new SecurityException();
            final ParcelFileDescriptor socket=ParcelFileDescriptor.CREATOR.createFromParcel(in);
            new Thread(new Runnable(){
                @Override public void run() {
                    try (ParcelFileDescriptor peer=socket) {
                        if (!Probe.gpu(peer.getFd(),false)) Log.e(Probe.TAG,"receiver failed");
                    } catch (IOException e) { Log.e(Probe.TAG,"close",e); }
                }
            },"consumer").start();
            out.writeNoException();
            out.writeInt(android.os.Process.myPid());
            return true;
        }
    };
    @Override public IBinder onBind(Intent intent) { return binder; }
}
