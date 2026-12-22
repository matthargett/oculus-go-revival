# Experimental GLES swapchain export

In the Pacific Android 14 guest, a renderer such as Chromium can run work
on an independent Vulkan device while OpenXR owns a GLES session. Passing
through a separate shared color target and then copying to a swapchain
adds an extra full-frame read and write. This optional Monado change lets
a cooperating renderer import the actual waited image directly.

Use `PACIFIC_DIRECT_AHB=1` with the [service build](build.sh). Rebuild
both ends from the same source. The default build remains unchanged.
The API is an experimental private contract, separate from Khronos or
upstream Monado extensions. It adds no broker, network or Binder API.

1. Check `xrEnumerateInstanceExtensionProperties` for version 1 of
   `XR_MNDX_android_hardware_buffer`. Enable it and
   `XR_KHR_opengl_es_enable` at instance creation.
2. Resolve this entry with `xrGetInstanceProcAddr` on that instance.

   ```c
   XrResult XRAPI_CALL xrGetSwapchainAHardwareBufferMNDX(
       XrSwapchain swapchain, uint32_t imageIndex, AHardwareBuffer **buffer);
   ```

3. Request a color attachment in GL_RGBA8 or GL_SRGB8_ALPHA8 with one
   layer, face, sample and mip, and zero create flags. The implementation
   only exposes matching unprotected RGBA8 storage with GPU_FRAMEBUFFER
   and GPU_SAMPLED_IMAGE usage. The storage is shared with the original
   GL name. No color conversion is performed. Respect the negotiated
   transfer function when writing non-binary colors.
4. Serialize each swapchain's calls. Query after a successful acquire
   and wait, using the waited index. A non-null output is cleared on
   failure. Bad indices return XR_ERROR_INDEX_OUT_OF_RANGE. Calling
   outside the wait/release interval or with a different owned index
   returns XR_ERROR_CALL_ORDER_INVALID. Ineligible storage returns
   XR_ERROR_FEATURE_UNSUPPORTED. Use the ordinary GLES path if the
   extension is missing or the buffer cannot be imported.
5. Success returns one acquired reference. Balance each with
   `AHardwareBuffer_release`. A retained handle keeps memory alive
   without extending the interval of allowed reads and writes.
   Never hand this capability to an untrusted renderer. A raw handle
   cannot be revoked at release. The runtime exports only the calling
   client's own swapchain, and adds no access to another session.
6. Treat contents as uninitialized. Initialize before exposing a
   readable image to another context. For explicit Vulkan interop, pass
   a native fence from GLES, acquire ownership from FOREIGN in GENERAL,
   render, release back to FOREIGN in GENERAL, export a sync_fd and wait
   for it on the GLES context before `xrReleaseSwapchainImage`. Retire
   all aliases before destroying the swapchain. The command grants no
   additional synchronization.

Run `python3 -B test_direct_ahb.py` for isolated C checks of the exact
entry point with stubbed handles. Device tests must additionally exercise
the Android loader, actual slot identity, queue transfers and display.
