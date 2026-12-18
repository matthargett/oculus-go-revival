// SPDX-License-Identifier: GPL-2.0-only
import java.io.IOException;
import java.io.File;
import java.nio.file.Files;

public final class TestPixels {
    public static void main(String[] args) throws Exception {
        File file=new File(args[0]);
        int[] rotated=Pixels.read(file.toString(),args[1]);
        byte[] source=Files.readAllBytes(file.toPath());
        for(int y=0;y<2560;++y) for(int x=0;x<1440;++x) {
            int i=17+3*((1439-x)*2560+y);
            int pixel=rotated[y*1440+x];
            if((pixel>>>24)!=255 || ((pixel>>16)&255)!=(source[i]&255)
                || ((pixel>>8)&255)!=(source[i+1]&255) || (pixel&255)!=(source[i+2]&255))
                throw new AssertionError("rotation or channel order");
        }
        try {
            Pixels.read(file.toString(),"0000000000000000000000000000000000000000000000000000000000000000");
            throw new AssertionError("wrong source hash accepted");
        } catch(IOException expected) {
            System.out.println("PASS "+file.getName()+" rotation, RGB and checksum rejection");
        }
    }
}
