// SPDX-License-Identifier: GPL-3.0-only
package android.view;
public class MotionEvent {
    public static final int ACTION_DOWN=0, ACTION_UP=1, ACTION_CANCEL=3;
    private final int action;
    public MotionEvent(int action) { this.action=action; }
    public int getActionMasked() { return action; }
}
