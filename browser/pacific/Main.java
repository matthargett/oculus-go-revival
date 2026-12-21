// SPDX-License-Identifier: BSD-3-Clause
package org.gorevival.webprobe;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;
import java.io.*;
import java.net.*;

import java.util.UUID;

public final class Main extends Activity {
    private final StringBuilder traces = new StringBuilder();
    private volatile boolean stopped;
    private TextView status;
    private boolean chrome;
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        status = new TextView(this);
        setContentView(status);
        chrome = "org.chromium.chrome".equals(getIntent().getStringExtra("browser"));
        new Thread(this::runServer, "PacificProbe").start();
    }
    @Override public void onDestroy() {
        stopped = true;
        super.onDestroy();
    }
    private synchronized void trace(String text) {
        traces.append("XRWEB ").append(text).append('\n');
        String output = traces.toString();
        Log.i("PacificWeb", text);
        runOnUiThread(() -> { if (!stopped) status.setText(output); });
    }
    @Override public synchronized void dump(String prefix, FileDescriptor fd,
                                             PrintWriter out, String[] args) {
        out.print(traces);
    }
    private void runServer() {
        try (ServerSocket socket = new ServerSocket(0,4,InetAddress.getByName("127.0.0.1"))) {
            String host = "127.0.0.1:" + socket.getLocalPort();
            String prefix = "/" + UUID.randomUUID() + "/";
            byte[] page;
            try (InputStream code = getAssets().open("index.html")) {
                ByteArrayOutputStream bytes = new ByteArrayOutputStream();
                byte[] buf = new byte[4096];
                for (int n; (n=code.read(buf))>=0;) bytes.write(buf,0,n);
                page = bytes.toByteArray();
            }
            trace("listening");
            runOnUiThread(() -> {
                if (stopped) return;
                try {
                    Intent load = new Intent(Intent.ACTION_VIEW, Uri.parse("http://" + host + prefix));
                    if (chrome) load.setClassName("org.chromium.chrome",
                                                 "com.google.android.apps.chrome.Main");
                    else load.setClassName("org.chromium.content_shell_apk",
                                           "org.chromium.content_shell_apk.ContentShellActivity");
                    startActivity(load);
                } catch (RuntimeException ex) { trace("launch " + ex); }
            });
            socket.setSoTimeout(1000);
            long deadline = System.nanoTime() + 50000000000L;
            boolean loaded = false;
            for (int n=0; n<128 && !stopped && System.nanoTime()<deadline; n++) {
                try (Socket client = socket.accept()) {
                    client.setSoTimeout(700);
                    String item = Loopback.read(client.getInputStream(), host, prefix, deadline);
                    boolean html = "".equals(item);
                    boolean entry = loaded && item != null && item.matches("record/[a-zA-Z0-9_.,:-]{1,640}");
                    Loopback.reply(client.getOutputStream(), html ? page : null, html || entry);
                    if (html) { loaded=true; trace("loaded"); }
                    if (entry) trace(item.substring(7));
                } catch (SocketTimeoutException e) {
                    // Empty speculative browser connections are normal.
                } catch (IOException dropped) { trace("client " + dropped); }
            }
        } catch (Exception e) { trace("server " + e); }
    }
}
