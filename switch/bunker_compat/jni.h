/* jni.h -- the part of the JNI interface Bunker's native code names, for building it into the
 * Switch loader (Makefile BUNKER=). Slots are at their standard indices, so a table of the
 * loader's fake JNIEnv (jni_fake.c) can be passed. MIT (see LICENSE). */
#ifndef BUNKER_COMPAT_JNI_H
#define BUNKER_COMPAT_JNI_H
#include <stdarg.h>
#include <stdint.h>

typedef uint8_t jboolean; typedef int8_t jbyte; typedef uint16_t jchar; typedef int16_t jshort;
typedef int32_t jint; typedef int64_t jlong; typedef float jfloat; typedef double jdouble;
typedef jint jsize;
typedef void *jobject; typedef jobject jclass; typedef jobject jstring; typedef jobject jarray;
typedef jarray jobjectArray; typedef jarray jintArray; typedef jarray jfloatArray;
typedef jobject jthrowable;
typedef struct _jmethodID *jmethodID; typedef struct _jfieldID *jfieldID;

#define JNI_FALSE 0
#define JNI_TRUE 1
#define JNI_OK 0
#define JNI_ERR (-1)
#define JNI_EDETACHED (-2)
#define JNI_VERSION_1_6 0x00010006
#define JNIEXPORT __attribute__((visibility("default")))
#define JNICALL

struct JNINativeInterface;
struct JNIInvokeInterface;
typedef const struct JNINativeInterface *JNIEnv;
typedef const struct JNIInvokeInterface *JavaVM;

struct JNINativeInterface {
  void *slot0_5[6];
  jclass (*FindClass)(JNIEnv *, const char *);                                   /* 6 */
  void *slot7_16[10];
  void (*ExceptionClear)(JNIEnv *);                                              /* 17 */
  void *slot18;
  jint (*PushLocalFrame)(JNIEnv *, jint);                                        /* 19 */
  jobject (*PopLocalFrame)(JNIEnv *, jobject);                                   /* 20 */
  jobject (*NewGlobalRef)(JNIEnv *, jobject);                                    /* 21 */
  void (*DeleteGlobalRef)(JNIEnv *, jobject);                                    /* 22 */
  void (*DeleteLocalRef)(JNIEnv *, jobject);                                     /* 23 */
  void *slot24_112[89];
  jmethodID (*GetStaticMethodID)(JNIEnv *, jclass, const char *, const char *);  /* 113 */
  jobject (*CallStaticObjectMethod)(JNIEnv *, jclass, jmethodID, ...);           /* 114 */
  void *slot115_128[14];
  jint (*CallStaticIntMethod)(JNIEnv *, jclass, jmethodID, ...);                 /* 129 */
  void *slot130_140[11];
  void (*CallStaticVoidMethod)(JNIEnv *, jclass, jmethodID, ...);                /* 141 */
  void *slot142_162[21];
  jstring (*NewString)(JNIEnv *, const jchar *, jsize);                          /* 163 */
  void *slot164_166[3];
  jstring (*NewStringUTF)(JNIEnv *, const char *);                               /* 167 */
  void *slot168;
  const char *(*GetStringUTFChars)(JNIEnv *, jstring, jboolean *);               /* 169 */
  void (*ReleaseStringUTFChars)(JNIEnv *, jstring, const char *);                /* 170 */
  jsize (*GetArrayLength)(JNIEnv *, jarray);                                     /* 171 */
  jobjectArray (*NewObjectArray)(JNIEnv *, jsize, jclass, jobject);              /* 172 */
  void *slot173;
  void (*SetObjectArrayElement)(JNIEnv *, jobjectArray, jsize, jobject);         /* 174 */
  void *slot175_178[4];
  jintArray (*NewIntArray)(JNIEnv *, jsize);                                     /* 179 */
  void *slot180;
  jfloatArray (*NewFloatArray)(JNIEnv *, jsize);                                 /* 181 */
  void *slot182_202[21];
  void (*GetIntArrayRegion)(JNIEnv *, jintArray, jsize, jsize, jint *);          /* 203 */
  void *slot204;
  void (*GetFloatArrayRegion)(JNIEnv *, jfloatArray, jsize, jsize, jfloat *);    /* 205 */
  void *slot206_210[5];
  void (*SetIntArrayRegion)(JNIEnv *, jintArray, jsize, jsize, const jint *);    /* 211 */
  void *slot212;
  void (*SetFloatArrayRegion)(JNIEnv *, jfloatArray, jsize, jsize, const jfloat *); /* 213 */
  void *slot214_218[5];
  jint (*GetJavaVM)(JNIEnv *, JavaVM **);                                        /* 219 */
  void *slot220_227[8];
  jboolean (*ExceptionCheck)(JNIEnv *);                                          /* 228 */
};

struct JNIInvokeInterface {
  void *slot0_3[4];
  jint (*AttachCurrentThread)(JavaVM *, JNIEnv **, void *);                      /* 4 */
  jint (*DetachCurrentThread)(JavaVM *);                                         /* 5 */
  jint (*GetEnv)(JavaVM *, void **, jint);                                       /* 6 */
};
#endif
