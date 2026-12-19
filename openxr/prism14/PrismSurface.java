package org.gorevival.xr14;
import android.app.NativeActivity;
import android.view.Surface;
import android.view.View;
import android.view.SurfaceHolder;

/** Keep NativeActivity in charge of the window; offer a public getter on the XR thread. */
public final class PrismSurface extends NativeActivity {
    private volatile Surface surface;
    private volatile boolean resumed;
    public Surface goXrSurface() { return resumed ? surface : null; }
    @Override public void surfaceCreated(SurfaceHolder holder) {
        super.surfaceCreated(holder);
        surface=holder.getSurface();
    }
    @Override public void surfaceChanged(SurfaceHolder holder,int format,int w,int h) {
        super.surfaceChanged(holder,format,w,h);
        surface=holder.getSurface();
    }
    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        surface=null;
        super.surfaceDestroyed(holder);
    }
    // Prevent Android navigation bars shrinking the two active eye rectangles.
    private void immersive() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }
    @Override protected void onResume() { super.onResume(); immersive(); resumed=true; }
    @Override public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) immersive();
    }
    @Override protected void onPause() { resumed=false; super.onPause(); }
}
