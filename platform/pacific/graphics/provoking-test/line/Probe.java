// SPDX-License-Identifier: Apache-2.0
package org.gorevival.xr14.linesample;

import android.app.Activity;
import android.os.Bundle;
import android.widget.TextView;

public final class Probe extends Activity {
    static { System.loadLibrary("linesample"); }
    private static native boolean probe();
    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        TextView text = new TextView(this);
        text.setText("Checking first and last vertex colors");
        setContentView(text);
        new Thread(() -> {
            final boolean ok = probe();
            runOnUiThread(() -> text.setText(ok ? "All flat-color probes passed" : "Failed or unsupported. See PacificLineTest."));
        }).start();
    }
}
