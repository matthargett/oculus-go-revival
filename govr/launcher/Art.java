package org.gorevival.launcher;

import android.graphics.*;
import java.nio.ByteBuffer;
import java.util.Random;

// Illustrate once at startup. Android's bitmap storage is premultiplied RGBA.
final class Art {
    private final Canvas c;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Random rng = new Random(547);
    private Art(Bitmap b) { c = new Canvas(b); }

    static void draw(int id, int w, int h, ByteBuffer out) {
        Bitmap b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Art a = new Art(b);
        if (id < 8) a.card(id % 4, id >= 4);
        else a.banner(id, w, h);
        b.copyPixelsToBuffer(out);
        b.recycle();
    }

    private void banner(int id, int w, int h) {
        c.translate(w / 2f, h / 2f);
        p.setColor(0xe5121c31);
        c.drawRoundRect(-w/2f, -h/2f, w/2f, h/2f, h/2f, h/2f, p);
        if (id == 8) {
            for (int i = 0; i < 3; i++) {
                int y = 15 - 16*i;
                poly(0xff38aac8 + i*0x00482518, -143,y, -113,y-15, -83,y, -113,y+15);
            }
            text("Library", 39, 20, 64, Color.WHITE);
        } else if (id == 9) {
            text("× / Vol +  Open     ·     PS  Home     ·     Hold Vol +  Connect", 0, 15, 46, Color.WHITE);
        } else if (id == 10) {
            text("Install Go Cinema or Prism to begin", 0, 16, 50, Color.WHITE);
        } else if (id == 11) {
            text("Look at a card to open", 0, 16, 50, Color.WHITE);
        } else if (id == 13) {
            text("Connecting   ·   Hold Share or Create + PS", 0, 15, 44, Color.WHITE);
        } else if (id == 14) {
            text("Controller connected", 0, 15, 46, Color.WHITE);
        } else if (id == 15) {
            text("No connection   ·   Check Bluetooth pairing", 0, 15, 44, 0xffffd4b0);
        } else {
            text("Could not open app", 0, 16, 50, 0xffffd4b0);
        }
    }

    private void text(String s, float x, float y, float size, int color) {
        p.setColor(color);
        p.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        p.setTextAlign(Paint.Align.CENTER);
        p.setTextSize(size);
        if (p.measureText(s) > c.getWidth()-64)
            p.setTextSize(size * (c.getWidth()-64) / p.measureText(s));
        c.drawText(s, x, y, p);
    }

    private void poly(int color, float... xy) {
        Path path = new Path();
        path.moveTo(xy[0], xy[1]);
        for (int i = 2; i < xy.length; i+=2) path.lineTo(xy[i], xy[i+1]);
        path.close();
        p.setColor(color);
        c.drawPath(path, p);
    }

    private void fade(float y, float end, int a, int b) {
        p.setShader(new LinearGradient(0, y, 0, end, a, b, Shader.TileMode.CLAMP));
        c.drawRect(0, y, 448, end, p);
        p.setShader(null);
    }

    private void glow(float x, float y, float r, int center) {
        p.setShader(new RadialGradient(x, y, r, center, center & 0xffffff, Shader.TileMode.CLAMP));
        c.drawCircle(x, y, r, p);
        p.setShader(null);
    }

    private void sky(int top, int bottom) {
        fade(0, 510, top, bottom);
        for (int i = 0; i < 100; i++) {
            p.setColor(0xccffffff);
            c.drawCircle(rng.nextInt(448), rng.nextInt(360), rng.nextFloat()*2.6f, p);
        }
    }

    private void cinema() {
        sky(0xff7f3162, 0xffff9851);
        glow(224, 237, 196, 0xffffe398);
        p.setColor(0xffffefb5);
        c.drawCircle(224, 237, 83, p);
        poly(0xffcd6261, 0,184, 94,160, 207,306, 307,209, 420,290, 448,480, 0,480);
        poly(0xff843057, 0,367, 142,282, 218,324, 354,208, 448,228, 448,480, 0,480);
        poly(0xff52214a, 0,300, 112,320, 260,390, 448,313, 448,520, 0,520);
        for (int side = 0; side < 2; side++) {
            c.save();
            if (side == 1) c.scale(-1, 1, 224, 0);
            for (int i = 0; i < 5; i++) {
                int x = 178 - 32*i;
                Path curtain = new Path();
                curtain.moveTo(0,0);
                curtain.lineTo(x,0);
                curtain.quadTo(x,129, x*.4f,240);
                curtain.lineTo(x*.66f,420);
                curtain.lineTo(0,420);
                p.setShader(new LinearGradient(0, 0, x, 30, 0xff3b0d2f, 0xffe84058, Shader.TileMode.CLAMP));
                c.drawPath(curtain, p);
                p.setShader(null);
            }
            poly(0xffffbf67, 0,229, 82,249, 78,263, 0,243);
            c.restore();
        }
        for (int i = 0; i < 3; i++) {
            p.setColor(new int[]{0xffb73750,0xff7d2142,0xff3c1834}[i]);
            for (int j = -1; j < 8; j++) {
                int x = 72*j + 36*(i%2), y = 364 + 33*i;
                c.drawRoundRect(x,y,x+68,y+84,20,20,p);
            }
        }
    }

    private void prism(int id, int top, int light, int mid, int deep) {
        sky(top, mid);
        glow(224, 240, 222, light);
        // Bands of illuminated mist rise behind the prism.
        for (int i = 0; i < 55; i++) {
            int x = rng.nextInt(510)-30;
            int y = 375 + rng.nextInt(86) - Math.abs(x-224)/5;
            p.setColor(id == 3 ? 0x39ffe3c7 : 0x28ffffff);
            c.drawOval(x-83, y-13, x+83, y+13, p);
        }
        c.save();
        c.rotate(id == 2 ? 19 : -19, 224, 234);
        RectF orbit = new RectF(34, 181, 414, 289);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(4);
        p.setColor(0xaaffffff);
        c.drawArc(orbit, 180, 180, false, p);
        p.setStyle(Paint.Style.FILL);
        c.restore();
        poly(mid, 224,66, 79,289, 232,383, 368,288);
        poly(light, 224,66, 79,289, 198,239);
        poly(0xfff6f5ff, 224,66, 198,239, 216,260);
        poly(deep, 224,66, 216,260, 368,288);
        poly(mid, 224,66, 329,246, 216,260);
        poly(deep, 79,289, 216,260, 232,383);
        poly(light, 232,383, 368,288, 275,312);
        poly(0x90ffffff, 79,289, 198,239, 216,260);
        c.save();
        c.rotate(id == 2 ? 19 : -19, 224, 234);
        p.setStyle(Paint.Style.STROKE);
        c.drawArc(orbit, 0, 180, false, p);
        p.setStyle(Paint.Style.FILL);
        c.drawCircle(66, 265, 9, p);
        c.restore();
        glow(208, 255, 56, 0xdfffffff);
    }

    private void card(int id, boolean selected) {
        RectF face = new RectF(12,12,436,628);
        Path clip = new Path();
        clip.addRoundRect(face, 32, 32, Path.Direction.CW);
        c.save();
        c.clipPath(clip);
        if (id == 0) cinema();
        if (id == 1) prism(id,0xff381765,0xffffb79c,0xfff84e6c,0xff7d1648);
        if (id == 2) prism(id,0xff003150,0xffa5ffe8,0xff02c3c2,0xff00538e);
        if (id == 3) prism(id,0xff47278c,0xffffecaf,0xffffaa3d,0xffbf4561);
        fade(328,509,0x00111a32,0xff111a32);
        fade(508,640,0xff111a32,0xff0a1021);
        String[] titles = {"Go Cinema","Prism","Prism","Prism Dawn"};
        String[] labels = {"VIDEO","VULKAN","OPENGL ES","DAWN"};
        int[] colors = {0xffffca91,0xffff9caa,0xff57ebe0,0xffffcc82};
        p.setLetterSpacing(0.11f);
        text(labels[id], 224, 488, 35, colors[id]);
        p.setLetterSpacing(0);
        text(titles[id], 224, 565, 64, Color.WHITE);
        c.restore();
        p.setStyle(Paint.Style.STROKE);
        p.setColor(selected ? 0xffa6ffef : 0x60ffffff);
        p.setStrokeWidth(selected ? 13 : 3);
        c.drawRoundRect(face, 32, 32, p);
    }
}
