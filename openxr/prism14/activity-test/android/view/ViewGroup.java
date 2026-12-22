// SPDX-License-Identifier: GPL-3.0-only
package android.view;
public class ViewGroup extends View {
    public SurfaceView child;
    public View getDecorView(){return this;}
    public static class LayoutParams {
        public static final int MATCH_PARENT=-1;
        public LayoutParams(int w,int h){assert w==-1 && h==-1;}
    }
    public void removeView(View v){assert child==v;child.parent=null;child=null;}
}
