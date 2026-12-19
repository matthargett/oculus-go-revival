// SPDX-License-Identifier: GPL-2.0-only
package org.gorevival.xr14.home;

final class Menu {
    static final int PREV=-1,NEXT=1,UP=2,DOWN=3,COLUMN=4;
    static final int LOSS=4;
    static final String EXTRA="org.gorevival.xr14.FADE_ON_LOSS";
    private volatile boolean fade;
    boolean fade(){ return fade; }
    void restore(boolean value){ fade=value; }
    boolean activate(int tile){
        if(tile!=LOSS) return false;
        fade=!fade;
        return true;
    }
    static boolean isPrism(int tile){return tile>=0 && tile<3;}
    static int initial(int current,int mask){
        int visible=(mask&15)|(1<<LOSS);
        return (visible & (1<<current))!=0 ? current:Integer.numberOfTrailingZeros(visible);
    }
    static int select(int current,int mask,int direction){
        int visible=(mask&15)|(1<<LOSS);
        if(direction==COLUMN && current!=LOSS && (visible&(1<<(current^1)))!=0)
            return current^1;
        if(direction==UP || direction==DOWN){
            int row=current/2, col=current%2;
            for(int step=1;step<=3;step++){
                int r=(row+(direction==DOWN?step:-step)+3)%3;
                if(r==2) return LOSS;
                int preferred=2*r+col;
                if((visible&(1<<preferred))!=0) return preferred;
                if((visible&(1<<(preferred^1)))!=0) return preferred^1;
            }
        }
        int delta=direction==PREV?-1:1;
        for(int step=1;step<=5;step++){
            int next=(current+delta*step+5)%5;
            if((visible&(1<<next))!=0) return next;
        }
        return LOSS;
    }
}
