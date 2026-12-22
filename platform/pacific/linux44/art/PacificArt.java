// SPDX-License-Identifier: GPL-2.0-only
import dalvik.system.PathClassLoader;
import java.io.File;
import java.lang.reflect.Method;
import java.util.Arrays;
import java.util.Locale;
import java.util.TimeZone;

public final class PacificArt {
    public static void main(String[] args) throws Exception {
        System.out.println("art vm=" + System.getProperty("java.vm.name") +
                           " version=" + System.getProperty("java.vm.version") +
                           " arch=" + System.getProperty("os.arch"));
        if (args.length != 1 || !new File(args[0]).isFile()) throw new AssertionError("sidecar dex");
        PathClassLoader loader = new PathClassLoader(args[0], PacificArt.class.getClassLoader());
        Class<?> cls = loader.loadClass("PacificPayload");
        if (cls.getClassLoader() != loader) throw new AssertionError("wrong class loader");
        Method entry = cls.getMethod("run", int.class);
        int sum = (Integer) entry.invoke(null, 1024);
        if (sum != 523776) throw new AssertionError("unexpected sidecar result");
        System.out.println("art sidecar=ok direct-buffer-sum=" + sum);
        byte[] data = "Pacific".getBytes("UTF-8");
        if (!Arrays.equals(data, new String(data, "UTF-8").getBytes("UTF-8"))) throw new AssertionError();
        if (!"I".equals("i".toUpperCase(Locale.US))) throw new AssertionError();
        System.out.println("art timezone=" + TimeZone.getTimeZone("UTC").getID());
        System.out.println("PACIFIC_ART_OK");
    }
}
