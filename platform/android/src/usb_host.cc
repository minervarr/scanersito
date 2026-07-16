#include "usb_host.hh"

#include <android/log.h>
#include <jni.h>

#define LOG_TAG "scanersito.usb"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)

namespace usbhost {

namespace {

// The open UsbDeviceConnection, pinned so the GC never closes our fd.
jobject g_connection = nullptr;

// JNI helpers — every framework call checks for a pending Java exception;
// swallowing one and calling on would abort the process.
bool clear_exception(JNIEnv* env)
{
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionClear();
    return true;
}

jobject call_obj(JNIEnv* env, jobject obj, const char* name, const char* sig, ...)
{
    jclass    cls = env->GetObjectClass(obj);
    jmethodID mid = env->GetMethodID(cls, name, sig);
    env->DeleteLocalRef(cls);
    if (!mid || clear_exception(env))
        return nullptr;

    va_list args;
    va_start(args, sig);
    jobject out = env->CallObjectMethodV(obj, mid, args);
    va_end(args);
    return clear_exception(env) ? nullptr : out;
}

int call_int(JNIEnv* env, jobject obj, const char* name)
{
    jclass    cls = env->GetObjectClass(obj);
    jmethodID mid = env->GetMethodID(cls, name, "()I");
    env->DeleteLocalRef(cls);
    if (!mid || clear_exception(env))
        return -1;
    int out = env->CallIntMethod(obj, mid);
    return clear_exception(env) ? -1 : out;
}

bool call_bool(JNIEnv* env, jobject obj, const char* name, const char* sig,
               jobject arg)
{
    jclass    cls = env->GetObjectClass(obj);
    jmethodID mid = env->GetMethodID(cls, name, sig);
    env->DeleteLocalRef(cls);
    if (!mid || clear_exception(env))
        return false;
    bool out = env->CallBooleanMethod(obj, mid, arg);
    return clear_exception(env) ? false : out;
}

// activity.getSystemService("usb") -> UsbManager
jobject usb_manager(JNIEnv* env, jobject activity)
{
    jstring name = env->NewStringUTF("usb");
    jobject mgr  = call_obj(env, activity, "getSystemService",
                            "(Ljava/lang/String;)Ljava/lang/Object;", name);
    env->DeleteLocalRef(name);
    return mgr;
}

// UsbManager.getDeviceList() values -> first UsbDevice with vendor_id.
jobject find_device(JNIEnv* env, jobject mgr, int vendor_id)
{
    jobject map = call_obj(env, mgr, "getDeviceList", "()Ljava/util/HashMap;");
    if (!map) return nullptr;
    jobject values = call_obj(env, map, "values", "()Ljava/util/Collection;");
    jobject it     = values ? call_obj(env, values, "iterator",
                                       "()Ljava/util/Iterator;")
                            : nullptr;
    if (!it) return nullptr;

    jclass    itCls   = env->GetObjectClass(it);
    jmethodID hasNext = env->GetMethodID(itCls, "hasNext", "()Z");
    jmethodID next    = env->GetMethodID(itCls, "next", "()Ljava/lang/Object;");
    env->DeleteLocalRef(itCls);

    while (env->CallBooleanMethod(it, hasNext)) {
        if (clear_exception(env)) break;
        jobject dev = env->CallObjectMethod(it, next);
        if (clear_exception(env) || !dev) break;
        if (call_int(env, dev, "getVendorId") == vendor_id)
            return dev;
        env->DeleteLocalRef(dev);
    }
    return nullptr;
}

} // namespace

FdResult acquire_device_fd(android_app* app, int vendor_id)
{
    FdResult result;

    JavaVM* vm  = app->activity->vm;
    JNIEnv* env = nullptr;
    if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
        result.error = "JNI attach failed";
        return result;
    }
    jobject activity = app->activity->clazz;

    jobject mgr = usb_manager(env, activity);
    if (!mgr) {
        result.error = "USB host service unavailable";
        return result;
    }

    jobject dev = find_device(env, mgr, vendor_id);
    if (!dev) {
        result.error = "scanner not attached (OTG)";
        return result;
    }

    if (!call_bool(env, mgr, "hasPermission",
                   "(Landroid/hardware/usb/UsbDevice;)Z", dev)) {
        // Ask; the caller retries after the user answers the dialog.
        jclass    mgrCls = env->GetObjectClass(mgr);
        jmethodID reqMid = env->GetMethodID(
            mgrCls, "requestPermission",
            "(Landroid/hardware/usb/UsbDevice;Landroid/app/PendingIntent;)V");
        env->DeleteLocalRef(mgrCls);

        jclass    intentCls  = env->FindClass("android/content/Intent");
        jmethodID intentCtor = env->GetMethodID(intentCls, "<init>",
                                                "(Ljava/lang/String;)V");
        jstring   action = env->NewStringUTF("io.nava.scanersito.USB");
        jobject   intent = env->NewObject(intentCls, intentCtor, action);

        jclass    piCls = env->FindClass("android/app/PendingIntent");
        jmethodID getBc = env->GetStaticMethodID(
            piCls, "getBroadcast",
            "(Landroid/content/Context;ILandroid/content/Intent;I)Landroid/app/PendingIntent;");
        const jint FLAG_IMMUTABLE = 0x04000000;
        jobject pi = env->CallStaticObjectMethod(piCls, getBc, activity, 0,
                                                 intent, FLAG_IMMUTABLE);
        if (!clear_exception(env) && pi) {
            env->CallVoidMethod(mgr, reqMid, dev, pi);
            clear_exception(env);
        }
        result.need_permission = true;
        return result;
    }

    jobject conn = call_obj(
        env, mgr, "openDevice",
        "(Landroid/hardware/usb/UsbDevice;)Landroid/hardware/usb/UsbDeviceConnection;",
        dev);
    if (!conn) {
        result.error = "openDevice failed";
        return result;
    }

    release_device(app); // drop any previous connection first
    g_connection = env->NewGlobalRef(conn);

    result.fd = call_int(env, conn, "getFileDescriptor");
    if (result.fd < 0)
        result.error = "no file descriptor from UsbDeviceConnection";
    else
        LOGI("USB device fd=%d (vendor %04x)", result.fd, vendor_id);
    return result;
}

void release_device(android_app* app)
{
    if (!g_connection)
        return;
    JNIEnv* env = nullptr;
    if (app->activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
        // UsbDeviceConnection.close() invalidates the fd, then drop the ref.
        jclass    cls = env->GetObjectClass(g_connection);
        jmethodID mid = env->GetMethodID(cls, "close", "()V");
        if (mid) {
            env->CallVoidMethod(g_connection, mid);
            clear_exception(env);
        }
        env->DeleteGlobalRef(g_connection);
    }
    g_connection = nullptr;
}

} // namespace usbhost
