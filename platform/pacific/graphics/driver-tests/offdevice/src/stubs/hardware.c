// SPDX-License-Identifier: Apache-2.0
// Stand-in for Android libhardware. The Adreno Vulkan driver asks for the "gralloc" module at
// instance creation, opens it as a gralloc1 device and fetches function 0x1000 (Qualcomm's
// GRALLOC1_FUNCTION_PERFORM). A placeholder module satisfies that; perform() always fails.
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
struct hw_module; struct hw_device;
struct hw_methods { int (*open)(const struct hw_module *,const char *,struct hw_device **); };
struct hw_module { uint32_t tag; uint16_t api,hal; const char *id,*name,*author; struct hw_methods *methods; void *dso; uint64_t reserved[25]; };
struct hw_device { uint32_t tag,version; struct hw_module *module; uint64_t reserved[12]; int (*close)(struct hw_device *); };
struct gralloc1_device { struct hw_device common; void (*getCapabilities)(struct gralloc1_device *,uint32_t *,int32_t *);
    void (*(*getFunction)(struct gralloc1_device *,int32_t))(void); };
static int32_t perform(struct gralloc1_device *d,int op,...) { (void)d; fprintf(stderr,"[stub] gralloc1 perform(op=%d) -> error\n",op); return 1; }
static void unsupported(void) { fprintf(stderr,"[stub] gralloc1 function called\n"); }
static void getCaps(struct gralloc1_device *d,uint32_t *n,int32_t *out) { (void)d;(void)out; if(n)*n=0; }
static void (*getFunction(struct gralloc1_device *d,int32_t desc))(void) { (void)d;
    fprintf(stderr,"[stub] gralloc1 getFunction(0x%x)\n",desc);
    return desc==0x1000 ? (void(*)(void))perform : unsupported; }
static int closeDev(struct hw_device *d) { (void)d; return 0; }
static struct gralloc1_device dev;
static int openDev(const struct hw_module *m,const char *id,struct hw_device **out) {
    fprintf(stderr,"[stub] gralloc open(%s)\n",id);
    dev.common.tag=0x48574454; dev.common.version=0x01000000; dev.common.module=(struct hw_module *)m; dev.common.close=closeDev;
    dev.getCapabilities=getCaps; dev.getFunction=getFunction; *out=&dev.common; return 0;
}
static struct hw_methods methods={openDev};
static struct hw_module gralloc={0x48574d54,0x0100,0,"gralloc","placeholder gralloc","fake",&methods,0,{0}};
int hw_get_module(const char *id,const struct hw_module **module) {
    if(id && !strcmp(id,"gralloc")) { fprintf(stderr,"[stub] hw_get_module(gralloc) -> placeholder\n"); *module=&gralloc; return 0; }
    fprintf(stderr,"[stub] hw_get_module(%s) -> ENOENT\n",id); if(module)*module=0; return -ENOENT;
}
int hw_get_module_by_class(const char *id,const char *inst,const struct hw_module **module){ (void)inst; return hw_get_module(id,module); }
