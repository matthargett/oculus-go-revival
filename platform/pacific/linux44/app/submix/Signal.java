// SPDX-License-Identifier: GPL-2.0-only
// Only the generated sequence and correlation scores leave this class.
final class Signal {
    static final int RATE=48000, LENGTH=255;
    static final int[] START={4800,16800,28800};
    static short[] stimulus() {
        short[] samples=new short[2*RATE];
        int x=0x6d274abc;
        for(int base:START) for(int i=0;i<LENGTH;i++) {
            x^=x<<13; x^=x>>>17; x^=x<<5;
            samples[2*(base+i)]=samples[2*(base+i)+1]=(short)(x<0?-6000:6000);
        }
        return samples;
    }

    static int find(short[] ref,int base,short[] received,int frames) {
        long power=0;
        int best=-1;
        double score=0;
        for(int i=0;i<frames;i++) {
            int a=received[2*i];
            power+=a*a;
            if(i>=LENGTH) {
                int b=received[2*(i-LENGTH)];
                power-=b*b;
            }
            if(i<LENGTH-1 || power==0) continue;
            int start=i-LENGTH+1;
            long dot=0;
            for(int j=0;j<LENGTH;j++) dot+=received[2*(start+j)]*(ref[2*(base+j)]>0?1:-1);
            double r=dot/Math.sqrt((double)power*LENGTH);
            if(r>score) { score=r;best=start; }
        }
        System.out.println("submix reference="+base+" captured="+best+" correlation="+score);
        return score>=0.72?best:-1;
    }
}
