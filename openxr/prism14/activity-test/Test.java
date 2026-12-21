// SPDX-License-Identifier: GPL-3.0-only
import android.view.*;
import android.app.*;
import org.gorevival.openxr.RuntimeSurface;
// A host-only callback-ordering test. No renderer or JNI is emulated.
public class Test {
    enum Scenario { CLOSE_BEFORE_ATTACH, DEAD, FINISHING, FAIL_ATTACH, DESTROY, CLOSE, CHANGED_UI }
    public static void main(String[]args) {
        for(Scenario mode : Scenario.values()) {
            Activity a=new Activity(),other=new Activity();
            RuntimeSurface r=new RuntimeSurface(a);
            assert r.surface()==null && a.root.child==null;
            if(mode==Scenario.CLOSE_BEFORE_ATTACH)r.close();
            if(mode==Scenario.DEAD)a.dead=true;
            if(mode==Scenario.FINISHING)a.finishing=true;
            if(mode==Scenario.FAIL_ATTACH)a.addingFails=true;
            a.drain();
            if(mode==Scenario.DESTROY || mode==Scenario.CLOSE || mode==Scenario.CHANGED_UI) {
                SurfaceView v=a.root.child;
                assert a.app.callback==r && v.callback==r;
                r.surfaceCreated(v);assert r.surface()==null;
                v.surface.valid=true;r.surfaceChanged(v,1,2560,1440);
                assert r.surface()==v.surface;
                r.onActivityPaused(other);assert r.surface()==v.surface;
                r.onActivityPaused(a);assert r.surface()==null;
                r.surfaceChanged(v,0,1,1);assert r.surface()==null;
                r.onActivityResumed(a);assert r.surface()==v.surface;
                r.surfaceDestroyed(v);assert r.surface()==null;
                v.surface=new Surface();v.surface.valid=true;r.surfaceCreated(v);
                assert r.surface()==v.surface;
                if(mode==Scenario.DESTROY){a.dead=true;r.onActivityDestroyed(a);}
                if(mode==Scenario.CHANGED_UI)a.root.flags=1024;
                r.close();assert r.surface()==null;
                r.onActivityResumed(a);assert r.surface()==null;
                a.drain();
                assert v.callback==null && v.parent==null;
            }
            assert r.surface()==null && a.root.child==null && a.app.callback==null;
            r.close();a.drain();
            assert a.dead || a.root.flags==(mode==Scenario.CHANGED_UI?1024:256);
        }
        System.out.println("7 activity lifecycle cases passed");
    }
}
