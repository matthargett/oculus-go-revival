// SPDX-License-Identifier: GPL-3.0-only
// A Java class in a runtime APK is not on the client app's classpath.
// Package these bytes into the signed native library. They are fixed at
// build time and never loaded from an external writable code path.
#include "build/activity-dex.h"
static jobject child;
static jmethodID closeChild;

static bool loadChild(JNIEnv *e,jobject owner) {
    if (e->PushLocalFrame(24)!=JNI_OK) { error(e);return false; }
    auto create=[&]() -> jobject {
        auto parent=e->FindClass("java/lang/ClassLoader");
        if(error(e)||!parent)return nullptr;
        auto system=e->GetStaticMethodID(parent,"getSystemClassLoader","()Ljava/lang/ClassLoader;");
        if(error(e)||!system)return nullptr;
        auto base=e->CallStaticObjectMethod(parent,system);
        if(error(e)||!base)return nullptr;
        auto find=e->GetMethodID(parent,"loadClass","(Ljava/lang/String;)Ljava/lang/Class;");
        if(error(e)||!find)return nullptr;
        auto memory=e->FindClass("dalvik/system/InMemoryDexClassLoader");
        if(error(e)||!memory)return nullptr;
        auto init=e->GetMethodID(memory,"<init>","(Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V");
        if(error(e)||!init)return nullptr;
        auto bytes=e->NewDirectByteBuffer(const_cast<unsigned char*>(activityDex),sizeof(activityDex));
        if(error(e)||!bytes)return nullptr;
        auto loader=e->NewObject(memory,init,bytes,base);
        if(error(e)||!loader)return nullptr;
        auto name=e->NewStringUTF("org.gorevival.openxr.RuntimeSurface");
        if(error(e)||!name)return nullptr;
        auto cls=static_cast<jclass>(e->CallObjectMethod(loader,find,name));
        if(error(e)||!cls)return nullptr;
        auto ctor=e->GetMethodID(cls,"<init>","(Landroid/app/Activity;)V");
        if(error(e)||!ctor)return nullptr;
        surface=e->GetMethodID(cls,"surface","()Landroid/view/Surface;");
        if(error(e)||!surface)return nullptr;
        closeChild=e->GetMethodID(cls,"close","()V");
        if(error(e)||!closeChild)return nullptr;
        auto local=e->NewObject(cls,ctor,owner);
        if(error(e)||!local)return nullptr;
        auto ref=e->NewGlobalRef(local);
        if(error(e)||!ref) {
            e->CallVoidMethod(local,closeChild);
            error(e);
            return nullptr;
        }
        return ref;
    };
    child=create();
    e->PopLocalFrame(nullptr);
    return child!=nullptr;
}
static void releaseChild(JNIEnv *e) {
    if(e && child) {
        e->CallVoidMethod(child,closeChild);
        if(error(e)) ERR("Activity child cleanup failed");
        e->DeleteGlobalRef(child);
    }
    child=nullptr;
    closeChild=nullptr;
}
