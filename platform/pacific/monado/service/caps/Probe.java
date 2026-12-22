// SPDX-License-Identifier: Apache-2.0
package org.gorevival.xr14.monadocaps;

import android.app.Activity;
import android.os.Bundle;
import android.widget.TextView;

public final class Probe extends Activity {
    static { System.loadLibrary("caps"); }
    private static native boolean probe();
    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        TextView text = new TextView(this);
        text.setText("Testing Vulkan device creation");
        setContentView(text);
        new Thread(() -> {
            final boolean ok = probe();
            runOnUiThread(() -> text.setText("Finished. See PacificVkCaps."));
        }).start();
    }
}
