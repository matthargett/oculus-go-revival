package org.gorevival.cinema;

import java.io.*;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;

public final class DtsJobTest {
    private static void check(boolean ok) {
        if (!ok) throw new AssertionError();
    }

    private static byte[] element(int id, byte[]... children) throws Exception {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        DataOutputStream out = new DataOutputStream(bytes);
        if (id > 255) out.writeInt(id);
        else out.write(id);
        int length = 0;
        for (byte[] child : children) length += child.length;
        check(length < 127);
        out.write(0x80 | length);
        for (byte[] child : children) out.write(child);
        return bytes.toByteArray();
    }

    private static byte[] track(int type, String codec) throws Exception {
        return element(0xae, element(0x86, codec.getBytes("US-ASCII")), element(0x83,new byte[]{(byte)type}));
    }

    private static void fixture(File movie, boolean expected, byte[]... tracks) throws Exception {
        try (FileOutputStream out = new FileOutputStream(movie)) {
            out.write(element(0x1a45dfa3));
            out.write(element(0x18538067, element(0x1654ae6b, tracks)));
        }
        check(StereoLayout.firstAudioDts(movie) == expected);
    }

    public static void main(String[] args) throws Exception {
        File root = Files.createTempDirectory("cinema-test").toFile();
        File fixture = new File(root, "sample ' test.MKV");
        byte[] video = track(1, "V_MPEG4/ISO/AVC"), dts = track(2, "A_DTS"), aac = track(2, "A_AAC");
        fixture(fixture, true, video, dts, aac);
        fixture(fixture, false, video, aac, dts);
        fixture(fixture, false, track(1, "A_DTS"));
        fixture(fixture, false, video);
        Files.write(fixture.toPath(), new byte[]{1,2,3});
        check(!StereoLayout.firstAudioDts(fixture));
        File helper = new File(root,"helper");
        Files.write(helper.toPath(), Arrays.asList("#!/bin/sh", "exit 7"));
        check(helper.setExecutable(true));
        try {
            new DtsJob(helper, root, fixture).call();
            throw new AssertionError("failed job should throw");
        } catch (IOException expected) {
            check(expected.getMessage().contains("failed 7"));
        }
        File cache = new File(root, "cinema-dts-v1");
        check(cache.list().length == 0);
        DtsJob job = new DtsJob(helper, root, fixture);
        job.cancel();
        try {
            job.call();
            throw new AssertionError("cancelled job should throw");
        } catch (InterruptedException expected) {
            check(cache.list().length == 0);
        }
        Files.write(helper.toPath(), Arrays.asList("#!/bin/sh", "exec sleep 10"));
        DtsJob active = new DtsJob(helper, root, fixture);
        FutureTask<File> run = new FutureTask<>(active);
        new Thread(run).start();
        long until = System.nanoTime() + TimeUnit.SECONDS.toNanos(2);
        while (cache.list().length == 0 && System.nanoTime() < until) Thread.sleep(10);
        check(cache.list().length == 1);
        active.cancel();
        try {
            run.get(2, TimeUnit.SECONDS);
            throw new AssertionError("running job should stop");
        } catch (ExecutionException expected) {
            check(expected.getCause() instanceof InterruptedException && cache.list().length == 0);
        }
        check(fixture.delete() && helper.delete());
        // Optional integration test with a local FFmpeg CLI and DTS Matroska fixtures.
        for (int i = 1; i < args.length; ++i) {
            File movie = new File(args[i]), ffmpeg = new File(args[0]);
            check(StereoLayout.firstAudioDts(movie));
            DtsJob first = new DtsJob(ffmpeg, root, movie);
            File result = first.call();
            check(result.length() > 0 && !first.reused);
            DtsJob second = new DtsJob(ffmpeg, root, movie);
            check(result.equals(second.call()) && second.reused);
            System.out.println(movie.getName() + " " + StereoLayout.hint(movie) + " -> " + result);
        }
        for (File cached : cache.listFiles()) check(cached.delete());
        check(cache.delete() && root.delete());
        System.out.println("DTS tests passed");
    }
}
