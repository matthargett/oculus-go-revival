// SPDX-License-Identifier: GPL-3.0-only
package android.view;
public class SurfaceView extends View implements SurfaceHolder {
    public Surface surface=new Surface();
    public Callback callback;
    public ViewGroup parent;
    public boolean top,focus=true,click=true;
    public SurfaceView(android.app.Activity a){}
    public void setFocusable(boolean f){focus=f;}
    public void setClickable(boolean f){click=f;}
    public void setZOrderOnTop(boolean z){top=z;}
    public void addCallback(Callback c){callback=c;}
    public void removeCallback(Callback c){assert callback==c;callback=null;}
    public SurfaceView getHolder(){return this;}
    public Surface getSurface(){return surface;}
    public Object getParent(){return parent;}
}
