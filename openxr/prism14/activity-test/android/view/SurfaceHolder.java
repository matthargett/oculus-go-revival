// SPDX-License-Identifier: GPL-3.0-only
package android.view;
public interface SurfaceHolder {
    interface Callback {
        void surfaceCreated(SurfaceHolder h);
        void surfaceChanged(SurfaceHolder h, int f,int w,int ht);
        void surfaceDestroyed(SurfaceHolder h);
    }
    Surface getSurface();
}
