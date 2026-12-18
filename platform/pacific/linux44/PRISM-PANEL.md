# Check both Prism images at the physical Go panel

A file with two images does not verify scanout. In this experiment an
authenticated shell displays the exact renderer output and checks the
two DSI links. This is an active test. Have a charged, unlocked Go with
a known return path, keep it off your head and leave the USB cable in
place. Use a private, offline RAM image. Do not run while another client
owns the panel.

Follow [the GPU procedure](LINEAGE-GPU.md) and append `--panel --hold 152`
to the builder. Use the [original APK renderer checks](../../../openxr/scene/full-eyes/apk/README.md).
Keep the signed APKs, libraries, previews and device-specific
[RGB distortion mesh](LAB.md) private. Use the same kernel tree and NDK
as the lab.

```sh
LAB="$PWD" KERNEL="$TREE" CC25="$CC25" sh build-prism-display.sh "$PRIVATE/prism-display"
adb -s PACIFICRAM push "$PRIVATE/prism-display" "$MESH" /data/local/tmp/
```

Use mesh.bin for the private v6 mesh filename. Wait for the renderers
to exit, then from a host shell with a new private results directory run

```sh
set -eu
for backend in vulkan gles dawn-gles; do
  for hz in 60 72; do
    for mode in raw mesh; do
      suffix= arg=
      if [ "$mode" = mesh ]; then suffix=mesh; arg=mesh.bin; fi
      adb -s PACIFICRAM shell "cd /data/local/tmp && ./prism-display prism-full-apk-$backend.ppm $hz $arg" \
        >"$RESULTS/apk-$backend-$hz$suffix"
    done
  done
done
python3 -B verify-prism-panel.py "$RESULTS" --self-test
```

The program checks the idle panel, validates the exact framebuffer layout,
rotates both eyes clockwise, alternates pages and perturbs each eye on
each physical link independently. Only the affected link's signature
should change. Both must return to baseline. It checks the measured
refresh intervals, restores the starting rate, blacks the pages and
powers the panel down. Stop on any failure and check its shutdown log.

On one Go all 12 combinations passed. Six tests measured 59.857–59.943 Hz
and six measured 71.820 Hz. All 1,080 hardware intervals were within 5%
of target. The mesh is resampled. The raw path uses an exact pixel rotation.
These are static images and direct framebuffer updates. This measures
neither sustained rendering nor pose-corrected presentation latency.
