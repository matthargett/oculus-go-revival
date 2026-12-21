// SPDX-License-Identifier: GPL-3.0-only
package android.view;
public class KeyEvent {
    public static final int KEYCODE_DPAD_CENTER=23, KEYCODE_BUTTON_A=96, KEYCODE_ENTER=66;
    public static final int ACTION_DOWN=0, ACTION_UP=1;
    private final int action;
    public boolean canceled;
    public KeyEvent(int action) { this.action=action; }
    public int getAction() { return action; }
    public boolean isCanceled() { return canceled; }
}
