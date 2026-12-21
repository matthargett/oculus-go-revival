// SPDX-License-Identifier: GPL-3.0-only
import android.view.*;
import android.app.*;
import org.gorevival.openxr.RuntimeSurface;
// A host-only callback-ordering test. No renderer or JNI is emulated.
public class Test {
    enum Scenario { CLOSE_BEFORE_ATTACH, DEAD, FINISHING, FAIL_ATTACH, DESTROY, CLOSE, CHANGED_UI }
    static void selectEvents() {
        Activity a=new Activity();
        RuntimeSurface r=new RuntimeSurface(a);
        a.drain();
        SurfaceView v=a.root.child;
        assert v.key==null && v.touch==null && !r.pollSelect();
        r.enableKeyTest();a.drain();
        assert v.focusableInTouchMode && v.key==r && v.touch==r && v.focusListener==r;
        MotionEvent down=new MotionEvent(MotionEvent.ACTION_DOWN);
        MotionEvent up=new MotionEvent(MotionEvent.ACTION_UP);
        KeyEvent press=new KeyEvent(KeyEvent.ACTION_DOWN);
        KeyEvent release=new KeyEvent(KeyEvent.ACTION_UP);
        int button=KeyEvent.KEYCODE_BUTTON_A;
        // A complete tap between polls still produces two transitions.
        assert v.touch.onTouch(v,down) && v.touch.onTouch(v,up);
        assert r.pollSelect() && !r.pollSelect() && !r.pollSelect();
        assert !v.key.onKey(v,999,press);
        assert v.key.onKey(v,button,press) && v.key.onKey(v,button,press);
        assert v.touch.onTouch(v,down) && v.key.onKey(v,button,release);
        assert r.pollSelect() && r.pollSelect();
        assert v.touch.onTouch(v,up) && !r.pollSelect();
        assert v.key.onKey(v,button,press);
        v.focusListener.onFocusChange(v,false);
        assert !r.pollSelect();
        a.focused=false;
        assert !v.touch.onTouch(v,down) && !v.key.onKey(v,button,press);
        a.focused=true;
        assert v.touch.onTouch(v,down);
        assert v.touch.onTouch(v,new MotionEvent(MotionEvent.ACTION_CANCEL)) && !r.pollSelect();
        assert v.key.onKey(v,button,press);
        release.canceled=true;
        assert v.key.onKey(v,button,release) && !r.pollSelect();
        assert v.touch.onTouch(v,down);
        r.onActivityPaused(a);
        assert !r.pollSelect() && !v.touch.onTouch(v,down);
        r.onActivityResumed(a);
        assert v.key.onKey(v,button,press) && r.pollSelect();
        r.close();a.drain();
        assert !r.pollSelect() && !r.onTouch(v,down);
    }
    public static void main(String[]args) {
        selectEvents();
        System.out.println("Focused select, cancellation and lifecycle checks passed");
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
