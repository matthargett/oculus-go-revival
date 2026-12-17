package org.chromium.components.webxr;

import android.graphics.SurfaceTexture;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Message;
import android.os.Messenger;
import android.os.Process;
import android.os.RemoteException;
import android.util.Log;
import android.view.Surface;
import java.util.concurrent.Semaphore;
import java.util.concurrent.TimeUnit;

// Construct, submit, latch and close on the XR thread. The remote
// producer can never queue a second frame until the first is latched.
final class FramePipe implements SurfaceTexture.OnFrameAvailableListener {
    private final SurfaceTexture texture;
    private long deadline;
    private int requested;
    private final HandlerThread events = new HandlerThread("Frame arrival");
    private final Semaphore ready = new Semaphore(0);
    private final Messenger gpu = XrSessionCoordinator.gpu;

    FramePipe(int name, int width, int height, String vertex, String fragment)
            throws RemoteException {
        texture = new SurfaceTexture(name);
        texture.setDefaultBufferSize(width, height);
        events.start();
        texture.setOnFrameAvailableListener(this, new Handler(events.getLooper()));
        Surface target = new Surface(texture);
        try {
            Bundle b = new Bundle();
            b.putParcelable("surface", target);
            b.putInt("width", width);
            b.putInt("height", height);
            b.putString("vertex", vertex);
            b.putString("fragment", fragment);
            send(GpuProducer.OPEN, b);
        } catch (RemoteException failure) {
            close();
            throw failure;
        } finally {
            target.release();
        }
        Log.i("PacificTest", "Consumer pid=" + Process.myPid());
    }

    private void send(int what, Bundle data) throws RemoteException {
        Message message = Message.obtain(null, what);
        message.setData(data);
        gpu.send(message);
    }

    @Override public void onFrameAvailable(SurfaceTexture t) { ready.release(); }

    boolean latch(float[] transform, float[] views) throws RemoteException {
        long stamp = System.nanoTime();
        // WebView and its virtual display can also post startup or stale
        // buffers. A null view array asks for another buffer for the same
        // request. Keep the original time limit across all retries.
        if (views != null) {
            ++requested;
            deadline = stamp + TimeUnit.MILLISECONDS.toNanos(
                    GpuProducer.WEBGL ? (requested == 1 ? 8000 : 2000) : 500);
            Bundle b = new Bundle();
            b.putLong("stamp", stamp);
            b.putInt("sequence", requested);
            b.putFloatArray("views", views);
            send(GpuProducer.FRAME, b);
        }
        try {
            long left = deadline - System.nanoTime();
            if (left < 0 || !ready.tryAcquire(left, TimeUnit.NANOSECONDS)) {
                Log.e("PacificTest", "Timed out waiting for producer");
                return false;
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return false;
        }
        texture.updateTexImage();
        if (!GpuProducer.WEBGL && texture.getTimestamp() != stamp) {
            Log.e("PacificTest", "Frame timestamp mismatch");
            return false;
        }
        texture.getTransformMatrix(transform);
        return true;
    }

    void close() {
        texture.setOnFrameAvailableListener(null);
        events.quitSafely();
        texture.release();
    }
}
