// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.xr14.home;

final class Menu {
    static final int PREV=-1,NEXT=1,ROW=2,COLUMN=3;
    static int select(int current,int mask,int direction){
        if(mask==0) return current;
        if(direction==ROW || direction==COLUMN){
            // A missing tile should never trap a D-pad user in a column.
            int adjacent=current^(direction==ROW?2:1);
            if((mask&(1<<adjacent))!=0) return adjacent;
            if((mask&(1<<(current^3)))!=0) return current^3;
            int other=mask & ~(1<<current);
            return other==0?current:Integer.numberOfTrailingZeros(other);
        }
        for(int step=1;step<=4;step++){
            int next=(current+direction*step)&3;
            if((mask&(1<<next))!=0) return next;
        }
        return current;
    }
}
