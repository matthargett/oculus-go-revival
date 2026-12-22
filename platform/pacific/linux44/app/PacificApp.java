// SPDX-License-Identifier: GPL-2.0-only
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.res.Resources;
import android.content.res.AssetManager;
import android.content.res.XmlResourceParser;
import android.os.Build;
import android.os.Parcel;
import android.os.Process;
import java.io.File;
import java.lang.reflect.Method;
import java.util.List;
import java.util.zip.ZipFile;

/** Standalone command in app_process64. The optional native probe resolves activity entry points only. */
public final class PacificApp {
    private static void require(boolean ok, String reason) {
        if (!ok) throw new AssertionError(reason);
    }
    private static Object publicField(Object object, String key) throws Exception {
        return object.getClass().getField(key).get(object);
    }
    private static void parse(Method parse, File apk, String packageName) throws Exception {
        require(apk.isFile(), "missing APK " + apk.getName());
        Object parser = parse.getDeclaringClass().getConstructor().newInstance();
        Object pkg = parse.invoke(parser, apk, 0);
        String name = (String) publicField(pkg, "packageName");
        ApplicationInfo info = (ApplicationInfo) publicField(pkg, "applicationInfo");
        require(packageName.equals(name) && name.equals(info.packageName), "package mismatch");
        require(info.minSdkVersion == 25 && info.targetSdkVersion == 25, "unexpected SDK");
        List<?> activities = (List<?>) publicField(pkg, "activities");
        boolean found = false;
        for (Object a : activities) {
            ActivityInfo activity = (ActivityInfo) publicField(a,"info");
            if ("android.app.NativeActivity".equals(activity.name) && activity.exported) found = true;
        }
        require(found, "NativeActivity missing or private");
        try (ZipFile zip = new ZipFile(apk)) {
            require(zip.getEntry("lib/arm64-v8a/libprism.so") != null,"arm64 libprism missing");
        }
        System.out.println("pacific-app parsed " + name + " sdk=25 target=25 NativeActivity arm64");
    }
    private static void manifest(File apk,String expected,boolean lite) throws Exception {
        String ns="http://schemas.android.com/apk/res/android";
        AssetManager am=AssetManager.class.getConstructor().newInstance();
        try {
            int cookie=(Integer)AssetManager.class.getMethod("addAssetPath",String.class).invoke(am,apk.getPath());
            require(cookie!=0,"addAssetPath failed");
            XmlResourceParser x=am.openXmlResourceParser(cookie,"AndroidManifest.xml");
            try {
                boolean pkg=false,sdk=false,nativeActivity=false,prism=false,vr=false;
                for(int event=x.next();event!=XmlResourceParser.END_DOCUMENT;event=x.next()) {
                    if(event!=XmlResourceParser.START_TAG) continue;
                    String tag=x.getName(), name=x.getAttributeValue(ns,"name");
                    if("manifest".equals(tag)) pkg=expected.equals(x.getAttributeValue(null,"package"));
                    if("uses-sdk".equals(tag)) sdk=x.getAttributeIntValue(ns,"minSdkVersion",-1)==25 &&
                        x.getAttributeIntValue(ns,"targetSdkVersion",-1)==25;
                    if("activity".equals(tag)) nativeActivity="android.app.NativeActivity".equals(name)
                        && x.getAttributeBooleanValue(ns,"exported",false);
                    if("meta-data".equals(tag)) {
                        String value=x.getAttributeValue(ns,"value");
                        if("android.app.lib_name".equals(name)) prism="prism".equals(value);
                        if("com.samsung.android.vr.application.mode".equals(name)) vr="vr_only".equals(value);
                    }
                }
                require(pkg && sdk && nativeActivity && prism && vr,"manifest mismatch "+expected);
                System.out.println("pacific-app manifest "+expected+" sdk=25 target=25 NativeActivity prism vr_only");
            } finally { x.close(); }
        } finally { am.close(); }
        if (lite) {
            Class<?> cls=Class.forName("android.content.pm.PackageParser");
            Object info=cls.getMethod("parseApkLite",File.class,int.class).invoke(null,apk,0);
            require(expected.equals(publicField(info,"packageName")) &&
                (Integer) publicField(info,"versionCode")==1 &&
                (Integer) publicField(info,"minSdkVersion")==25 &&
                (Integer) publicField(info,"targetSdkVersion")==25,"ApkLite mismatch");
            System.out.println("pacific-app ApkLite "+expected+" version=1");
        }
    }
    public static void main(String[] args) {
        try {
            int uid=Process.myUid();
            System.out.println("pacific-app entered uid=" + uid + " sdk=" + Build.VERSION.SDK_INT
                    + " arch=" + System.getProperty("os.arch"));
            require(uid == 2000 && Build.VERSION.SDK_INT == 34 && Process.is64Bit(), "wrong process");
            Parcel p=Parcel.obtain();
            try {
                p.writeInt(0x53444247); p.setDataPosition(0);
                require(p.readInt() == 0x53444247, "parcel mismatch");
            } finally { p.recycle(); }
            String res=Resources.getSystem().getResourceName(android.R.string.ok);
            require("android:string/ok".equals(res), "framework resources unavailable");
            System.out.println("pacific-app framework Parcel and " + res + " verified");
            Class<?> cls=Class.forName("android.content.pm.PackageParser");
            Method method=cls.getMethod("parsePackage",File.class,int.class);
            String[] names={"org.gorevival.prism", "org.gorevival.prism.gles", "org.gorevival.prism.dawn"};
            boolean render=args.length==4 && "--render".equals(args[3]);
            boolean lite=render || (args.length==4 && "--lite-native".equals(args[3]));
            boolean assets=lite || (args.length==4 && "--assets-native".equals(args[3]));
            boolean nativeCheck=assets || (args.length==4 && "--native".equals(args[3]));
            require(args.length==names.length || nativeCheck, "three APKs expected");
            for (int i=0;i<names.length;i++) {
                if (assets) manifest(new File(args[i]),names[i],lite);
                else parse(method, new File(args[i]), names[i]);
            }
            System.out.println(lite ? "PACIFIC_APKLITE_OK" : assets ? "PACIFIC_ASSETS_OK" : "PACIFIC_FRAMEWORK_OK");
            if (nativeCheck) {
                for (int i=0;i<names.length;i++) PrismNative.check(new File(args[i]),i==0,render);
                System.out.println("PACIFIC_NATIVE_LINK_OK");
                if (render) System.out.println("PACIFIC_RENDER_OK");
            }
        } catch (Throwable e) {
            e.printStackTrace(System.err);
            System.exit(2);
        }
    }
}
