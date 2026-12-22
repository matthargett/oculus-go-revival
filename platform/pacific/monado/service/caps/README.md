# Vulkan device-creation control

After the service build, run `bash build.sh "$OUTPUT"` here to sign a
separate probe with the same disposable key. Place caps.apk next to the
other activity APKs and execute run.sh. Collect the PacificVkCaps lines.

The APK lists the actual advertised extensions. It then calls vkCreateDevice
using the Monado client extension set on a Vulkan 1.0 and 1.1 instance,
first without surface extensions and then with them. The latter also
checks adding swapchain. The negative control explicitly requests the
absent VK_KHR_image_format_list to reproduce the legacy failure. A device
handle plus a resolved vkGetAndroidHardwareBufferPropertiesANDROID entry
point is a narrow test. Validate actual import and frame delivery separately
with the OpenXR apps.

With the [format-list volume](../../../graphics/format-lists), the
public loader should report the name exactly once at version 1.
Check the one-short enumeration and enabled device creation. Check
the two external image queries independently. For regular 2D, array
and cube images, counts 0, 1 and 2 should allow 2, 1 and 2 views
respectively. An empty list permits all compatible formats. The
allocation exercise uses a mutable UNORM image and UNORM/sRGB views.
The images are local and these calls do not establish that GPU cube
hardware buffers can be shared.

For 2D images, clear through each view with 0.5 on all four channels.
Read back every RGBA pixel after the transfer fence. Expect RGB near
128 via UNORM and 188 via sRGB, with alpha near 128 in both. A view
counts only after readback passes. Array and cube cases exercise local
creation and binding only.

The import check uses the same UNORM/sRGB pair and the Android external
memory type. It tries the external-memory node alone and both orderings
with the format list. Check the importable flag, dedicated allocation,
binding, post-bind requirements and both views for one and two layers.
Single-layer imports also run the clear and readback check.
