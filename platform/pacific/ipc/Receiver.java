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
            int uid=android.os.Process.myUid();
            int caller=Binder.getCallingUid();
            if (Probe.SERVICE.equals(getPackageName())) {
                enforceCallingPermission("org.gorevival.xr14.ipc.permission.EXCHANGE","exchange");
                if (caller!=Probe.peerUid(Receiver.this,Probe.CLIENT)) throw new SecurityException();
                Log.i(Probe.TAG,"signed caller_uid="+caller+" receiver_uid="+uid);
            } else if (caller!=uid) throw new SecurityException();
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
            out.writeInt(uid);
            return true;
        }
    };
    @Override public IBinder onBind(Intent intent) { return binder; }
}
