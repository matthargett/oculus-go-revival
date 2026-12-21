// SPDX-License-Identifier: GPL-3.0-only
package android.view;
public class View {
    public static final int SYSTEM_UI_FLAG_IMMERSIVE_STICKY=1,SYSTEM_UI_FLAG_FULLSCREEN=2,
        SYSTEM_UI_FLAG_HIDE_NAVIGATION=4,SYSTEM_UI_FLAG_LAYOUT_STABLE=8,
        SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN=16,SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION=32;
    public int flags=256;
    public int getSystemUiVisibility(){return flags;}
    public void setSystemUiVisibility(int ui){flags=ui;}
}
