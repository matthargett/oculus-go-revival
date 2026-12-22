// SPDX-License-Identifier: MIT
package org.freedesktop.monado.auxiliary;

import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;

public final class SystemUiController {
    private final View root;
    public SystemUiController(View root) { this.root = root; }
    public void hide() {
        root.post(() -> {
            WindowInsetsController ui = root.getWindowInsetsController();
            if (ui != null) ui.hide(WindowInsets.Type.systemBars());
        });
    }
}
