/*
 * Minimal OpenXR client for the off-device kernel training workload.
 *
 * Talks to an out-of-process runtime (monado-service) through the OpenXR
 * loader, uses XR_KHR_vulkan_enable2 on whatever Vulkan driver the guest has
 * (Mesa lavapipe under QEMU) and submits a fixed number of stereo projection
 * frames. Each frame does what a real client does on the kernel side:
 * xrWaitFrame / xrBeginFrame / xrLocateViews / xrSyncActions, acquire + wait +
 * release of one swapchain image per eye, one queue submission per eye that is
 * waited for with a fence, and xrEndFrame with one projection layer.
 *
 * usage: xrloop WARM FRAMES [MARKFD ACKFD]
 *   WARM    frames submitted before the measured window
 *   FRAMES  frames submitted inside the measured window
 *   MARKFD  one byte is written here when the window starts ('W') and when it
 *           ends ('D'); after each byte the client blocks until it reads one
 *           byte from ACKFD, so the parent can sample counters at a fixed
 *           point of the frame loop.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <vulkan/vulkan.h>
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#define CHK(call)                                                              \
	do {                                                                   \
		XrResult r_ = (call);                                          \
		if (XR_FAILED(r_)) {                                           \
			printf("XRLOOP FAIL %s = %d\n", #call, (int)r_);       \
			exit(2);                                               \
		}                                                              \
	} while (0)
#define VCHK(call)                                                             \
	do {                                                                   \
		VkResult r_ = (call);                                          \
		if (r_ != VK_SUCCESS) {                                        \
			printf("XRLOOP FAIL %s = %d\n", #call, (int)r_);       \
			exit(3);                                               \
		}                                                              \
	} while (0)

#define MAX_IMAGES 8

static XrInstance inst;
static XrSession session;
static XrSessionState state = XR_SESSION_STATE_UNKNOWN;
static int running, exiting;

/* extension entry points are not exported by the loader */
static PFN_xrGetVulkanGraphicsRequirements2KHR pGetVulkanGraphicsRequirements2KHR;
static PFN_xrCreateVulkanInstanceKHR pCreateVulkanInstanceKHR;
static PFN_xrGetVulkanGraphicsDevice2KHR pGetVulkanGraphicsDevice2KHR;
static PFN_xrCreateVulkanDeviceKHR pCreateVulkanDeviceKHR;

static uint64_t now_ns(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
}

static void poll_events(void)
{
	XrEventDataBuffer ev = { XR_TYPE_EVENT_DATA_BUFFER };

	while (xrPollEvent(inst, &ev) == XR_SUCCESS) {
		if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
			XrEventDataSessionStateChanged *sc = (void *)&ev;

			state = sc->state;
			if (state == XR_SESSION_STATE_READY) {
				XrSessionBeginInfo bi = { XR_TYPE_SESSION_BEGIN_INFO };

				bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
				CHK(xrBeginSession(session, &bi));
				running = 1;
			} else if (state == XR_SESSION_STATE_STOPPING) {
				CHK(xrEndSession(session));
				running = 0;
			} else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING) {
				exiting = 1;
			}
		}
		ev.type = XR_TYPE_EVENT_DATA_BUFFER;
		ev.next = NULL;
	}
}

static void mark(int markfd, int ackfd, char c)
{
	char a;

	if (markfd < 0)
		return;
	if (write(markfd, &c, 1) != 1 || read(ackfd, &a, 1) != 1) {
		printf("XRLOOP FAIL mark %c\n", c);
		exit(4);
	}
}

static void barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to)
{
	VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };

	b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
	b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
	b.oldLayout = from;
	b.newLayout = to;
	b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	b.image = img;
	b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	b.subresourceRange.levelCount = 1;
	b.subresourceRange.layerCount = 1;
	vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL,
			     0, NULL, 1, &b);
}

int main(int argc, char **argv)
{
	long warm = argc > 1 ? atol(argv[1]) : 10, frames = argc > 2 ? atol(argv[2]) : 300;
	int markfd = argc > 4 ? atoi(argv[3]) : -1, ackfd = argc > 4 ? atoi(argv[4]) : -1;
	long submitted = 0, loops = 0, skipped = 0;
	uint64_t t0, t_first = 0;

	setvbuf(stdout, NULL, _IOLBF, 0);

	/* instance */
	const char *exts[] = { XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME };
	XrInstanceCreateInfo ici = { XR_TYPE_INSTANCE_CREATE_INFO };
	strcpy(ici.applicationInfo.applicationName, "xrloop");
	ici.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
	ici.enabledExtensionCount = 1;
	ici.enabledExtensionNames = exts;
	CHK(xrCreateInstance(&ici, &inst));

	CHK(xrGetInstanceProcAddr(inst, "xrGetVulkanGraphicsRequirements2KHR",
				  (PFN_xrVoidFunction *)&pGetVulkanGraphicsRequirements2KHR));
	CHK(xrGetInstanceProcAddr(inst, "xrCreateVulkanInstanceKHR", (PFN_xrVoidFunction *)&pCreateVulkanInstanceKHR));
	CHK(xrGetInstanceProcAddr(inst, "xrGetVulkanGraphicsDevice2KHR",
				  (PFN_xrVoidFunction *)&pGetVulkanGraphicsDevice2KHR));
	CHK(xrGetInstanceProcAddr(inst, "xrCreateVulkanDeviceKHR", (PFN_xrVoidFunction *)&pCreateVulkanDeviceKHR));

	XrInstanceProperties ip = { XR_TYPE_INSTANCE_PROPERTIES };
	CHK(xrGetInstanceProperties(inst, &ip));
	printf("XRLOOP runtime \"%s\" %u.%u.%u\n", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion),
	       XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion));

	XrSystemGetInfo sgi = { XR_TYPE_SYSTEM_GET_INFO };
	XrSystemId sys;
	sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
	CHK(xrGetSystem(inst, &sgi, &sys));
	XrSystemProperties sp = { XR_TYPE_SYSTEM_PROPERTIES };
	CHK(xrGetSystemProperties(inst, sys, &sp));

	uint32_t nviews = 0;
	XrViewConfigurationView vcv[2] = { { XR_TYPE_VIEW_CONFIGURATION_VIEW }, { XR_TYPE_VIEW_CONFIGURATION_VIEW } };
	CHK(xrEnumerateViewConfigurationViews(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &nviews, vcv));
	printf("XRLOOP system \"%s\" views=%u %ux%u\n", sp.systemName, nviews, vcv[0].recommendedImageRectWidth,
	       vcv[0].recommendedImageRectHeight);

	/* Vulkan through the runtime (XR_KHR_vulkan_enable2) */
	XrGraphicsRequirementsVulkan2KHR greq = { XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR };
	CHK(pGetVulkanGraphicsRequirements2KHR(inst, sys, &greq));

	VkApplicationInfo ai = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
	ai.pApplicationName = "xrloop";
	ai.apiVersion = VK_API_VERSION_1_0;
	VkInstanceCreateInfo vici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
	vici.pApplicationInfo = &ai;
	XrVulkanInstanceCreateInfoKHR xvici = { XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR };
	xvici.systemId = sys;
	xvici.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
	xvici.vulkanCreateInfo = &vici;
	VkInstance vki;
	VkResult vr;
	CHK(pCreateVulkanInstanceKHR(inst, &xvici, &vki, &vr));
	VCHK(vr);

	XrVulkanGraphicsDeviceGetInfoKHR gdgi = { XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR };
	gdgi.systemId = sys;
	gdgi.vulkanInstance = vki;
	VkPhysicalDevice pd;
	CHK(pGetVulkanGraphicsDevice2KHR(inst, &gdgi, &pd));
	VkPhysicalDeviceProperties pdp;
	vkGetPhysicalDeviceProperties(pd, &pdp);
	printf("XRLOOP vulkan device \"%s\"\n", pdp.deviceName);

	uint32_t nqf = 16, qfi = 0;
	VkQueueFamilyProperties qf[16];
	vkGetPhysicalDeviceQueueFamilyProperties(pd, &nqf, qf);
	for (uint32_t i = 0; i < nqf; i++)
		if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
			qfi = i;
			break;
		}
	float prio = 1.0f;
	VkDeviceQueueCreateInfo dqci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
	dqci.queueFamilyIndex = qfi;
	dqci.queueCount = 1;
	dqci.pQueuePriorities = &prio;
	VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
	dci.queueCreateInfoCount = 1;
	dci.pQueueCreateInfos = &dqci;
	XrVulkanDeviceCreateInfoKHR xdci = { XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR };
	xdci.systemId = sys;
	xdci.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
	xdci.vulkanPhysicalDevice = pd;
	xdci.vulkanCreateInfo = &dci;
	VkDevice dev;
	CHK(pCreateVulkanDeviceKHR(inst, &xdci, &dev, &vr));
	VCHK(vr);
	VkQueue queue;
	vkGetDeviceQueue(dev, qfi, 0, &queue);

	VkCommandPoolCreateInfo cpci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
	cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	cpci.queueFamilyIndex = qfi;
	VkCommandPool pool;
	VCHK(vkCreateCommandPool(dev, &cpci, NULL, &pool));
	VkCommandBufferAllocateInfo cbai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
	cbai.commandPool = pool;
	cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	cbai.commandBufferCount = 1;
	VkCommandBuffer cb;
	VCHK(vkAllocateCommandBuffers(dev, &cbai, &cb));
	VkFenceCreateInfo fci = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
	VkFence fence;
	VCHK(vkCreateFence(dev, &fci, NULL, &fence));

	/* session */
	XrGraphicsBindingVulkan2KHR gb = { XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR };
	gb.instance = vki;
	gb.physicalDevice = pd;
	gb.device = dev;
	gb.queueFamilyIndex = qfi;
	gb.queueIndex = 0;
	XrSessionCreateInfo sci = { XR_TYPE_SESSION_CREATE_INFO };
	sci.next = &gb;
	sci.systemId = sys;
	CHK(xrCreateSession(inst, &sci, &session));

	XrReferenceSpaceCreateInfo rsci = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
	rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
	rsci.poseInReferenceSpace.orientation.w = 1.0f;
	XrSpace space;
	CHK(xrCreateReferenceSpace(session, &rsci, &space));

	/* one boolean action so that xrSyncActions has something to do, as in a real client */
	XrActionSetCreateInfo asci = { XR_TYPE_ACTION_SET_CREATE_INFO };
	strcpy(asci.actionSetName, "main");
	strcpy(asci.localizedActionSetName, "main");
	XrActionSet aset;
	CHK(xrCreateActionSet(inst, &asci, &aset));
	XrActionCreateInfo aci = { XR_TYPE_ACTION_CREATE_INFO };
	aci.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
	strcpy(aci.actionName, "select");
	strcpy(aci.localizedActionName, "select");
	XrAction act;
	CHK(xrCreateAction(aset, &aci, &act));
	XrPath prof, sel;
	CHK(xrStringToPath(inst, "/interaction_profiles/khr/simple_controller", &prof));
	CHK(xrStringToPath(inst, "/user/hand/right/input/select/click", &sel));
	XrActionSuggestedBinding sb = { act, sel };
	XrInteractionProfileSuggestedBinding ipsb = { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
	ipsb.interactionProfile = prof;
	ipsb.countSuggestedBindings = 1;
	ipsb.suggestedBindings = &sb;
	CHK(xrSuggestInteractionProfileBindings(inst, &ipsb));
	XrSessionActionSetsAttachInfo saai = { XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
	saai.countActionSets = 1;
	saai.actionSets = &aset;
	CHK(xrAttachSessionActionSets(session, &saai));

	/* swapchains, one per eye */
	uint32_t nfmt = 0;
	int64_t fmts[64], fmt;
	CHK(xrEnumerateSwapchainFormats(session, 64, &nfmt, fmts));
	fmt = fmts[0];
	for (uint32_t i = 0; i < nfmt; i++)
		if (fmts[i] == VK_FORMAT_R8G8B8A8_SRGB) {
			fmt = fmts[i];
			break;
		}
	XrSwapchain sc[2];
	XrSwapchainImageVulkan2KHR img[2][MAX_IMAGES];
	uint32_t nimg[2];
	for (int e = 0; e < 2; e++) {
		XrSwapchainCreateInfo scci = { XR_TYPE_SWAPCHAIN_CREATE_INFO };

		scci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT |
				  XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
		scci.format = fmt;
		scci.sampleCount = 1;
		scci.width = vcv[e].recommendedImageRectWidth;
		scci.height = vcv[e].recommendedImageRectHeight;
		scci.faceCount = 1;
		scci.arraySize = 1;
		scci.mipCount = 1;
		CHK(xrCreateSwapchain(session, &scci, &sc[e]));
		for (int i = 0; i < MAX_IMAGES; i++) {
			img[e][i].type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR;
			img[e][i].next = NULL;
		}
		CHK(xrEnumerateSwapchainImages(sc[e], MAX_IMAGES, &nimg[e], (void *)img[e]));
	}
	printf("XRLOOP swapchains format=%lld images=%u warm=%ld frames=%ld\n", (long long)fmt, nimg[0], warm, frames);

	t0 = now_ns();
	while (!exiting && submitted < warm + frames) {
		poll_events();
		if (!running) {
			struct timespec ts = { 0, 2000000 };

			if (++loops > 30000) {
				printf("XRLOOP FAIL session never became ready (state %d)\n", (int)state);
				exit(5);
			}
			nanosleep(&ts, NULL);
			continue;
		}

		XrFrameState fs = { XR_TYPE_FRAME_STATE };
		XrFrameWaitInfo fwi = { XR_TYPE_FRAME_WAIT_INFO };
		XrFrameBeginInfo fbi = { XR_TYPE_FRAME_BEGIN_INFO };
		CHK(xrWaitFrame(session, &fwi, &fs));
		CHK(xrBeginFrame(session, &fbi));

		XrActiveActionSet aas = { aset, XR_NULL_PATH };
		XrActionsSyncInfo asi = { XR_TYPE_ACTIONS_SYNC_INFO };
		asi.countActiveActionSets = 1;
		asi.activeActionSets = &aas;
		xrSyncActions(session, &asi); /* XR_SESSION_NOT_FOCUSED is fine */

		XrCompositionLayerProjectionView pv[2];
		XrCompositionLayerProjection layer = { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
		const XrCompositionLayerBaseHeader *layers[1] = { (void *)&layer };
		XrFrameEndInfo fei = { XR_TYPE_FRAME_END_INFO };
		fei.displayTime = fs.predictedDisplayTime;
		fei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;

		if (fs.shouldRender) {
			XrViewLocateInfo vli = { XR_TYPE_VIEW_LOCATE_INFO };
			XrViewState vs = { XR_TYPE_VIEW_STATE };
			XrView views[2] = { { XR_TYPE_VIEW }, { XR_TYPE_VIEW } };
			uint32_t nv = 0;

			vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
			vli.displayTime = fs.predictedDisplayTime;
			vli.space = space;
			CHK(xrLocateViews(session, &vli, &vs, 2, &nv, views));

			for (int e = 0; e < 2; e++) {
				XrSwapchainImageAcquireInfo sai = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
				XrSwapchainImageWaitInfo swi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
				XrSwapchainImageReleaseInfo sri = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
				uint32_t idx = 0;

				CHK(xrAcquireSwapchainImage(sc[e], &sai, &idx));
				swi.timeout = XR_INFINITE_DURATION;
				CHK(xrWaitSwapchainImage(sc[e], &swi));

				VkCommandBufferBeginInfo cbbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
				VkClearColorValue col = { { (submitted & 63) / 63.0f, e ? 0.2f : 0.8f, 0.3f, 1.0f } };
				VkImageSubresourceRange rng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
				VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };

				cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
				VCHK(vkBeginCommandBuffer(cb, &cbbi));
				barrier(cb, img[e][idx].image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
					VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
				vkCmdClearColorImage(cb, img[e][idx].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &col, 1,
						     &rng);
				barrier(cb, img[e][idx].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
					VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
				VCHK(vkEndCommandBuffer(cb));
				si.commandBufferCount = 1;
				si.pCommandBuffers = &cb;
				VCHK(vkQueueSubmit(queue, 1, &si, fence));
				VCHK(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX));
				VCHK(vkResetFences(dev, 1, &fence));

				CHK(xrReleaseSwapchainImage(sc[e], &sri));

				memset(&pv[e], 0, sizeof(pv[e]));
				pv[e].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
				pv[e].pose = views[e].pose;
				pv[e].fov = views[e].fov;
				pv[e].subImage.swapchain = sc[e];
				pv[e].subImage.imageRect.extent.width = vcv[e].recommendedImageRectWidth;
				pv[e].subImage.imageRect.extent.height = vcv[e].recommendedImageRectHeight;
			}
			layer.space = space;
			layer.viewCount = 2;
			layer.views = pv;
			fei.layerCount = 1;
			fei.layers = layers;
		}
		CHK(xrEndFrame(session, &fei));

		if (!fs.shouldRender) {
			skipped++;
			continue;
		}
		if (!submitted)
			t_first = now_ns();
		submitted++;
		if (submitted == warm)
			mark(markfd, ackfd, 'W');
		if (submitted == warm + frames)
			mark(markfd, ackfd, 'D');
	}
	printf("XRLOOP DONE submitted=%ld skipped=%ld setup_ms=%llu loop_ms=%llu\n", submitted, skipped,
	       (unsigned long long)((t_first - t0) / 1000000), (unsigned long long)((now_ns() - t_first) / 1000000));

	/* orderly shutdown */
	if (running) {
		xrRequestExitSession(session);
		for (int i = 0; i < 2000 && !exiting; i++) {
			poll_events();
			if (running) {
				/* the runtime only moves to STOPPING while frames keep coming */
				XrFrameState fs = { XR_TYPE_FRAME_STATE };
				XrFrameEndInfo fei = { XR_TYPE_FRAME_END_INFO };

				if (XR_FAILED(xrWaitFrame(session, NULL, &fs)) || XR_FAILED(xrBeginFrame(session, NULL)))
					break;
				fei.displayTime = fs.predictedDisplayTime;
				fei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
				xrEndFrame(session, &fei);
			}
		}
	}
	xrDestroySwapchain(sc[0]);
	xrDestroySwapchain(sc[1]);
	xrDestroySession(session);
	xrDestroyInstance(inst);
	printf("XRLOOP EXIT ok\n");
	return submitted == warm + frames ? 0 : 6;
}
