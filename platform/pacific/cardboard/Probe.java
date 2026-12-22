// SPDX-License-Identifier: Apache-2.0
package org.gorevival.xr14.cardboard;

import android.app.Activity;
import android.os.Bundle;
import android.widget.TextView;

public final class Probe extends Activity {
    static { System.loadLibrary("tracker"); }
    private static native boolean probe();
    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        TextView text = new TextView(this);
        text.setText("Checking Android motion sensors with Cardboard");
        setContentView(text);
        new Thread(() -> {
            final boolean ok = probe();
            runOnUiThread(() -> text.setText(ok ? "Pass" : "Failed. See GoCardboard log."));
        }).start();
    }
}
