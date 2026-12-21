// SPDX-License-Identifier: BSD-3-Clause
package org.gorevival.websamples;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;
import java.io.*;

public final class Main extends Activity implements SampleServer.Events {
    private final StringBuilder report = new StringBuilder();
    private final SampleServer server = new SampleServer(this);
    private String sample;
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        TextView status = new TextView(this);
        status.setText("Opening offline WebXR samples…");
        setContentView(status);
        sample = getIntent().getStringExtra("sample");
        if (sample == null) sample = "probe.html";
        if (!SampleServer.safe(sample) || !sample.endsWith(".html")) {log("invalid page");return;}
        if (getIntent().getBooleanExtra("everest",false))
            server.everest=new File("/data/local/tmp/apks/everest.mp4");
        server.substitute=getIntent().getBooleanExtra("substitute",false);
        new Thread(() -> {
            try {
                server.run(new File("/data/local/tmp/apks/samples.zip"));
                log("stopped");
            } catch (Exception e) { log("server:"+e); }
        },"SampleServer").start();
    }
    @Override public void onDestroy() {
        server.stopped=true;
        super.onDestroy();
    }
    public InputStream asset(String name) throws IOException {return getAssets().open(name);}
    public synchronized void log(String value) {
        if (report.length()<32768) report.append("XRSAMPLE ").append(value).append('\n');
        if (!value.startsWith("root:")) Log.i("PacificSample",value);
    }
    @Override public synchronized void dump(String prefix, FileDescriptor fd,PrintWriter out,String[] args) {
        out.print(report);
    }
    public void ready(String base) {
        log("root:"+base);
        runOnUiThread(() -> {
            if (server.stopped || getIntent().getBooleanExtra("serveOnly",false)) return;
            try {
                Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(base+sample));
                intent.setClassName("org.chromium.chrome","com.google.android.apps.chrome.Main");
                startActivity(intent);
            } catch (RuntimeException e) {log("launch:"+e);}
        });
    }
}
