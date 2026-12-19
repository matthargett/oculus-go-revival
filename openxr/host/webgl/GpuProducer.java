package org.chromium.components.webxr;

import android.app.Presentation;
import android.app.Service;
import android.content.Intent;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Message;
import android.os.Messenger;
import android.os.Process;
import android.util.Base64;
import android.util.Log;
import android.view.Surface;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.webkit.ConsoleMessage;
import android.webkit.WebChromeClient;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Arrays;
import org.json.JSONObject;

// Only a packaged page may draw. This service has no exported entry
// point, no network permission, no JS interface and no URL parameter.
public final class GpuProducer extends Service {
    static final boolean WEBGL = true;
    static final int OPEN = 1, FRAME = 2;
    private static final String TAG = "PacificTest";
    private final Messenger messages = new Messenger(new Handler(this::consume));
    private Surface target;
    private VirtualDisplay display;
    private Presentation screen;
    private WebView page;
    private boolean ready;
    private Bundle pending;
    private int frames;

    @Override public IBinder onBind(Intent intent) { return messages.getBinder(); }

    private boolean consume(Message message) {
        try {
            if (message.what == OPEN) {
                release();
                open(message.getData());
            } else if (message.what == FRAME && page != null) {
                pending = message.getData();
                draw();
            }
        } catch (RuntimeException | IOException failure) {
            Log.e(TAG, "WebGL producer failed", failure);
            release();
        }
        return true;
    }

    private void open(Bundle b) throws IOException {
        target = b.getParcelable("surface");
        int width = b.getInt("width"), height = b.getInt("height");
        DisplayManager manager = (DisplayManager) getSystemService(DISPLAY_SERVICE);
        display = manager.createVirtualDisplay("Go WebGL", width, height, 160, target,
                DisplayManager.VIRTUAL_DISPLAY_FLAG_PRESENTATION |
                DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY);
        if (display == null) throw new IllegalStateException("No private display");
        screen = new Presentation(this, display.getDisplay(), android.R.style.Theme_Black_NoTitleBar_Fullscreen);
        Window window = screen.getWindow();
        window.setType(WindowManager.LayoutParams.TYPE_PRIVATE_PRESENTATION);
        window.addFlags(WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED |
                        WindowManager.LayoutParams.FLAG_FULLSCREEN);
        window.setWindowAnimations(0);
        window.getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
        page = new WebView(screen.getContext());
        WebSettings settings = page.getSettings();
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setBlockNetworkLoads(true);
        settings.setJavaScriptEnabled(true);
        settings.setCacheMode(WebSettings.LOAD_NO_CACHE);
        page.setWebChromeClient(new WebChromeClient() {
            @Override public boolean onConsoleMessage(ConsoleMessage msg) {
                Log.i(TAG, "WebGL JS " + msg.lineNumber() + " " + msg.message());
                return true;
            }
        });
        page.setWebViewClient(new WebViewClient() {
            @Override public boolean shouldOverrideUrlLoading(WebView view, String url) {
                return true;
            }

            @Override public void onPageFinished(WebView view, String url) {
                if (view != page || ready) return;
                Log.i(TAG, "WebView hardware=" + view.isHardwareAccelerated() + " viewport=" +
                        view.getWidth() + "x" + view.getHeight());
                String start = "start(" + width + "," + height + "," +
                        JSONObject.quote(b.getString("vertex")) + "," +
                        JSONObject.quote(b.getString("fragment")) + ")";
                view.evaluateJavascript(start, result -> {
                    if (view != page) return;
                    if (!"true".equals(result) || !view.isHardwareAccelerated()) {
                        Log.e(TAG, "WebGL startup failed " + result);
                        return;
                    }
                    ready = true;
                    draw();
                });
            }
        });
        screen.setContentView(page);
        screen.show();
        window.setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (InputStream in = getAssets().open("probe.html")) {
            byte[] chunk = new byte[4096];
            int n;
            while ((n = in.read(chunk)) != -1) bytes.write(chunk, 0, n);
        }
        page.loadData(Base64.encodeToString(bytes.toByteArray(), Base64.NO_WRAP), "text/html", "base64");
        Log.i(TAG, "WebGL producer pid=" + Process.myPid() + " size=" + width + "x" + height);
    }

    private void draw() {
        if (!ready || pending == null) return;
        float[] views = pending.getFloatArray("views");
        int id = pending.getInt("sequence");
        pending = null;
        page.evaluateJavascript("submit(" + id + "," + Arrays.toString(views) + ")", null);
        ++frames;
    }

    private void release() {
        ready = false;
        pending = null;
        if (screen != null) screen.dismiss();
        if (page != null) {
            if (page.getParent() instanceof ViewGroup) ((ViewGroup) page.getParent()).removeView(page);
            page.destroy();
            page = null;
            Log.i(TAG, "WebGL requests=" + frames);
        }
        if (display != null) display.release();
        if (target != null) target.release();
        screen = null;
        display = null;
        target = null;
        frames = 0;
    }

    @Override public void onDestroy() {
        release();
        super.onDestroy();
    }
}
