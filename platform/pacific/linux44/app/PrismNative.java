// SPDX-License-Identifier: GPL-2.0-only
import android.system.Os;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

// Extract only the three known direct dependencies to fresh RAM files.
final class PrismNative {
    private static void extract(ZipFile apk, File dest) throws Exception {
        ZipEntry entry=apk.getEntry("lib/arm64-v8a/" + dest.getName());
        if (entry==null || entry.getSize()<64 || entry.getSize()>32*1024*1024)
            throw new IOException("missing or oversized library");
        if (!dest.createNewFile()) throw new IOException("unexpected preexisting library");
        long left=entry.getSize();
        byte[] block=new byte[65536];
        try (InputStream in=apk.getInputStream(entry); FileOutputStream out=new FileOutputStream(dest)) {
            for (int n; (n=in.read(block))!=-1;) {
                left-=n;
                if (left<0) throw new IOException("oversized library");
                out.write(block,0,n);
            }
        }
        if (left!=0) throw new IOException("truncated library");
        Os.chmod(dest.getPath(),0444);
    }

    static void check(File apkFile, boolean pixel, boolean render) throws Exception {
        File dir=new File("/data/local/tmp","prism-"+Long.toHexString(System.nanoTime()));
        if (!dir.mkdir()) throw new IOException("cannot create private directory");
        File prism=new File(dir,"libprism.so");
        File xr=new File(dir,"libopenxr_loader.so");
        File vk=new File(dir,"libgo_vk.so");
        try {
            Os.chmod(dir.getPath(),0700);
            try (ZipFile zip=new ZipFile(apkFile)) {
                extract(zip,prism);
                extract(zip,xr);
                if (pixel) extract(zip,vk);
            }
            String helper=new File(apkFile.getParentFile(),"check-native").getAbsolutePath();
            ProcessBuilder pb=new ProcessBuilder(helper,prism.getPath(),xr.getPath());
            if (pixel) pb.command().add(vk.getPath());
            pb.environment().clear();
            pb.environment().put("ANDROID_ROOT","/system");
            pb.environment().put("ANDROID_DATA","/data");
            pb.environment().put("LD_LIBRARY_PATH",dir.getPath()+":/system/lib64:/apex/com.android.art/lib64:"
                +"/apex/com.android.i18n/lib64:/apex/com.android.os.statsd/lib64:/apex/com.android.conscrypt/lib64");
            Process process=pb.redirectErrorStream(true).start();
            try (BufferedReader reader=new BufferedReader(new InputStreamReader(process.getInputStream()))) {
                for (String line;(line=reader.readLine())!=null;) System.out.println(line);
            }
            int status=process.waitFor();
            if (status!=0) throw new IOException("native probe failed status="+status);
            System.out.println("pacific-native linked " + apkFile.getName());
            if (render) {
                String exe=pixel?"run-vulkan":"run-gles";
                String soDir=dir.getAbsolutePath();
                ProcessBuilder renderer=new ProcessBuilder("/system/bin/toybox","timeout","-s","KILL","18",
                    new File(apkFile.getParentFile(),exe).getAbsolutePath());
                renderer.environment().clear();
                renderer.environment().put("ANDROID_ROOT","/system");
                renderer.environment().put("ANDROID_DATA","/data");
                renderer.environment().put("TMPDIR","/data/local/tmp");
                renderer.environment().put("LD_LIBRARY_PATH",soDir);
                Process gpu=renderer.redirectErrorStream(true).start();
                try (BufferedReader reader=new BufferedReader(new InputStreamReader(gpu.getInputStream()))) {
                    for (String line;(line=reader.readLine())!=null;) System.out.println(line);
                }
                if (gpu.waitFor()!=0) throw new IOException("renderer failed " + apkFile.getName());
                System.out.println("pacific-native rendered " + apkFile.getName());
            }
        } finally {
            prism.delete(); xr.delete(); vk.delete();
            if (!dir.delete()) throw new IOException("native cleanup");
        }
    }
}
