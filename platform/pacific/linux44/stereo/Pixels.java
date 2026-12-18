// SPDX-License-Identifier: GPL-2.0-only
import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.security.DigestInputStream;
import java.security.MessageDigest;

final class Pixels {
    static final int W=1440,H=2560;
    private static final byte[] HEADER="P6\n2560 1440\n255\n".getBytes(StandardCharsets.US_ASCII);
    static int[] read(String filename,String expected) throws Exception {
        File file=new File(filename);
        if(!file.isFile() || file.length()!=HEADER.length+3L*W*H)
            throw new IOException("Expected a full 2560x1440 RGB PPM");
        int[] out=new int[W*H];
        int l=0x811c9dc5,r=l,diff=0;
        MessageDigest hash=MessageDigest.getInstance("SHA-256");
        try(DataInputStream in=new DataInputStream(new DigestInputStream(new FileInputStream(file),hash))) {
            byte[] header=new byte[HEADER.length];
            in.readFully(header);
            if(!Arrays.equals(HEADER,header)) throw new IOException("Incorrect P6 header");
            byte[] row=new byte[H*3];
            for(int y=0;y<W;y++) {
                in.readFully(row);
                for(int u=0;u<H;u++) {
                    int i=u*3, a=row[i]&255, b=row[i+1]&255, c=row[i+2]&255;
                    int pos=u*W+(W-1-y);
                    out[pos]=0xff000000|(a<<16)|(b<<8)|c;
                    int rgba=0xff000000|a|(b<<8)|(c<<16);
                    if(u<H/2) l=(l^rgba)*16777619;
                    else {
                        r=(r^rgba)*16777619;
                        if(out[pos]!=out[pos-W*H/2]) diff++;
                    }
                }
            }
            if(in.read()!=-1) throw new IOException("Unexpected trailing bytes");
        }
        byte[] sha=hash.digest();
        for(int i=0;i<sha.length;i++)
            if((sha[i]&255)!=Integer.parseInt(expected.substring(i*2,i*2+2),16))
                throw new IOException("Unexpected stereo frame digest");
        if(diff<=W*H/2000 || l==r) throw new IOException("Insufficient stereo separation");
        System.out.printf("PRISM_SF top_down=%08x/%08x diff=%d%n",l,r,diff);
        return out;
    }
}
