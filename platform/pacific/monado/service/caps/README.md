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
