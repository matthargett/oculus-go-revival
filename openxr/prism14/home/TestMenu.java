// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.xr14.home;

public final class TestMenu {
    public static void main(String[] args){
        int checked=0;
        for(int mask=0;mask<16;mask++) for(int i=0;i<4;i++){
            for(int d:new int[]{Menu.PREV,Menu.NEXT,Menu.ROW,Menu.COLUMN}){
                int next=Menu.select(i,mask,d);
                if(mask==0) assert next==i;
                else{
                    assert (mask&(1<<next))!=0;
                    if(Integer.bitCount(mask)>1) assert next!=i;
                }
                checked++;
            }
            if((mask&(1<<i))!=0) {
                int seen=0;
                int k=i;
                for(int j=0;j<4;j++){k=Menu.select(k,mask,Menu.NEXT);seen|=1<<k;}
                assert seen==mask;
            }
        }
        assert Menu.select(1,7,Menu.ROW)==2;
        assert Menu.select(0,15,Menu.ROW)==2;
        assert Menu.select(2,15,Menu.COLUMN)==3;
        System.out.println(checked+" menu transitions passed");
    }
}
