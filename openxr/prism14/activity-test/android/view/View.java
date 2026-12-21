// SPDX-License-Identifier: GPL-3.0-only
package android.view;
public class View {
    public static final int SYSTEM_UI_FLAG_IMMERSIVE_STICKY=1,SYSTEM_UI_FLAG_FULLSCREEN=2,
        SYSTEM_UI_FLAG_HIDE_NAVIGATION=4,SYSTEM_UI_FLAG_LAYOUT_STABLE=8,
        SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN=16,SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION=32;
    public interface OnKeyListener { boolean onKey(View v,int key,KeyEvent event); }
    public interface OnTouchListener { boolean onTouch(View v,MotionEvent event); }
    public interface OnFocusChangeListener { void onFocusChange(View v,boolean focused); }
    public OnKeyListener key;
    public OnTouchListener touch;
    public OnFocusChangeListener focusListener;
    public boolean focusableInTouchMode;
    public void setFocusableInTouchMode(boolean b){focusableInTouchMode=b;}
    public void setOnKeyListener(OnKeyListener listener){key=listener;}
    public void setOnTouchListener(OnTouchListener listener){touch=listener;}
    public void setOnFocusChangeListener(OnFocusChangeListener listener){focusListener=listener;}
    public boolean requestFocus(){return focusableInTouchMode;}
    public int flags=256;
    public int getSystemUiVisibility(){return flags;}
    public void setSystemUiVisibility(int ui){flags=ui;}
}
