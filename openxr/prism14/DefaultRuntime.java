// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.openxr;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Build;
import android.system.Os;
import android.util.Log;
import java.io.File;

// One device default for the disposable Pacific Android 14 image.
// The installable broker remains first in the standard loader's search order.
public final class DefaultRuntime extends ContentProvider {
    private static final String AUTHORITY="org.khronos.openxr.system_runtime_broker";
    private static final String LIB="libpacificxr.so";
    private static final String[] ALL={"_id","package_name","native_lib_dir","so_filename","has_functions"};

    @Override public boolean onCreate() { return true; }
    @Override public Cursor query(Uri uri, String[] projection, String selection,
                                   String[] args, String order) {
        if (!("content://"+AUTHORITY+"/openxr/1/abi/arm64-v8a/runtimes/active").equals(uri.toString())
                || selection!=null || args!=null || order!=null) return null;
        if (Build.VERSION.SDK_INT!=34 || !"4.4.302-pacific".equals(Os.uname().release)
                || !new File("/linkerconfig/ram-vold").isFile()) return null;
        String dir=getContext().getApplicationInfo().nativeLibraryDir;
        if (dir==null || !new File(dir,LIB).isFile()) return null;
        String[] keys=projection==null?ALL:projection;
        if (keys.length==0 || keys.length>ALL.length) return null;
        Object[] row=new Object[keys.length];
        for (int i=0;i<keys.length;i++) {
            if (keys[i]==null) return null;
            switch(keys[i]) {
                case "_id": row[i]=1; break;
                case "package_name": row[i]=getContext().getPackageName(); break;
                case "native_lib_dir": row[i]=dir; break;
                case "so_filename": row[i]=LIB; break;
                case "has_functions": row[i]=0; break;
                default: return null;
            }
        }
        MatrixCursor result=new MatrixCursor(keys,1);
        result.addRow(row);
        Log.i("PacificBroker","Default OpenXR 1 arm64-v8a active");
        return result;
    }
    @Override public String getType(Uri uri) { return null; }
    @Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException(); }
    @Override public int update(Uri uri, ContentValues v, String s, String[] a) { throw new UnsupportedOperationException(); }
    @Override public int delete(Uri uri, String s, String[] a) { throw new UnsupportedOperationException(); }
}
