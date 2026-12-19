// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.xr14.home;

public final class TestMenu {
    public static void main(String[] args){
        int checked=0;
        for(int mask=0;mask<16;mask++) for(int i=0;i<5;i++){
            int visible=mask|16;
            assert (visible&(1<<Menu.initial(i,mask)))!=0;
            for(int d:new int[]{Menu.PREV,Menu.NEXT,Menu.UP,Menu.DOWN,Menu.COLUMN}){
                int next=Menu.select(i,mask,d);
                assert (visible&(1<<next))!=0;
                if(mask!=0) assert next!=i;
                checked++;
            }
            if((visible&(1<<i))!=0) {
                for(int delta:new int[]{Menu.PREV,Menu.NEXT}){
                    int seen=0, k=i;
                    for(int j=0;j<5;j++){k=Menu.select(k,mask,delta);seen|=1<<k;}
                    assert seen==visible;
                }
            }
        }
        Menu m=new Menu();
        assert !m.fade();
        assert Menu.initial(0,15)==0;
        assert Menu.select(0,15,Menu.COLUMN)==1;
        assert Menu.select(0,15,Menu.DOWN)==2;
        assert Menu.select(1,7,Menu.DOWN)==2;
        assert Menu.select(2,7,Menu.DOWN)==Menu.LOSS;
        assert Menu.select(0,15,Menu.UP)==Menu.LOSS;
        assert Menu.select(0,15,Menu.PREV)==Menu.LOSS;
        assert m.activate(Menu.LOSS);
        assert m.fade();
        Menu resumed=new Menu();
        resumed.restore(m.fade());
        assert resumed.fade();
        assert Menu.select(Menu.LOSS,15,Menu.DOWN)==0;
        assert Menu.select(Menu.LOSS,15,Menu.NEXT)==0;
        for(int i=0;i<4;i++) {
            assert !resumed.activate(i);
            assert resumed.fade();
            assert Menu.isPrism(i)==(i<3);
        }
        assert resumed.activate(Menu.LOSS);
        assert !resumed.fade();
        assert "org.gorevival.xr14.FADE_ON_LOSS".equals(Menu.EXTRA);
        System.out.println(checked+" menu transitions and tracking-loss policy passed");
    }
}
