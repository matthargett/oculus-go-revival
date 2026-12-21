// SPDX-License-Identifier: GPL-3.0-only
package android.app;
import android.view.*;
import java.util.ArrayDeque;
public class Activity {
    public boolean focused=true;
    public boolean hasWindowFocus(){return focused;}
    public boolean finishing, dead, addingFails;
    public Application app=new Application();
    public ViewGroup root=new ViewGroup();
    public ArrayDeque<Runnable> ui=new ArrayDeque<>();
    public void runOnUiThread(Runnable r){ui.add(r);}
    public void drain(){while(!ui.isEmpty())ui.remove().run();}
    public boolean isDestroyed(){return dead;}
    public boolean isFinishing(){return finishing;}
    public Application getApplication(){return app;}
    public ViewGroup getWindow(){return root;}
    public void addContentView(SurfaceView v,ViewGroup.LayoutParams p) {
        if(addingFails)throw new IllegalStateException();
        assert v.top && !v.focus && !v.click;
        assert root.child==null;root.child=v;v.parent=root;
    }
}
