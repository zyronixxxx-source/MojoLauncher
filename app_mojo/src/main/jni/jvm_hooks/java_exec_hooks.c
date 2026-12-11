//
// Created by maks on 05.01.2025.
//

#include "jvm_hooks.h"
#include <libgen.h>
#include <string.h>
#include <stdlib.h>
#include <dlfcn.h>

#include "utils.h"

static jint (*orig_ProcessImpl_forkAndExec)(JNIEnv *env, jobject process, jint mode, jbyteArray helperpath, jbyteArray prog, jbyteArray argBlock, jint argc, jbyteArray envBlock, jint envc, jbyteArray dir, jintArray std_fds, jboolean redirectErrorStream);

static char* ffmpeg_path;

// Turn a C-style string into a Java byte array
static jbyteArray stringToBytes(JNIEnv *env, const char* string) {
    const jsize string_data_len = (jsize)(strlen(string) + 1);
    jbyteArray result = (*env)->NewByteArray(env, (jsize)string_data_len);
    (*env)->SetByteArrayRegion(env, result, 0, (jsize)string_data_len, (const jbyte*) string);
    return result;
}

// Replace the env block with the one that has the desired LD_LIBRARY_PATH/PATH.
static void replaceLibPathInEnvBlock(JNIEnv *env, jbyteArray* envBlock, jint* envc, const char* directory) {
    static bool env_block_replacement_warning = false;
    if(*envBlock != NULL && !env_block_replacement_warning) {
        printf("exec_hooks WARN: replaceLibPathInEnvBlock does not preserve original env. Please notify PojavLauncherTeam if you need that feature\\n");
        env_block_replacement_warning = true;
    }
    char envStr[1024];
    jsize new_envl = snprintf(envStr, sizeof(envStr) / sizeof(char), "LD_LIBRARY_PATH=%s%cPATH=%s", directory, 0 ,directory) + 1;
    jbyteArray newBlock = (*env)->NewByteArray(env, new_envl);
    (*env)->SetByteArrayRegion(env, newBlock, 0, new_envl, (jbyte*) envStr);
    *envBlock = newBlock;
    *envc = 2;
}

/**
 * Hooked version of java.lang.UNIXProcess.forkAndExec()
 * which is used to handle the "open" command and "ffmpeg" invocations
 */
static jint hooked_ProcessImpl_forkAndExec(JNIEnv *env, jobject process, jint mode, jbyteArray helperpath, jbyteArray prog, jbyteArray argBlock, jint argc, jbyteArray envBlock, jint envc, jbyteArray dir, jintArray std_fds, jboolean redirectErrorStream) {
    const char *pProg = (char *)((*env)->GetByteArrayElements(env, prog, NULL));
    const char* pProgBaseName = basename(pProg);
    const size_t basename_len = strlen(pProgBaseName);
    char prog_basename[basename_len + 1];
    memcpy(prog_basename, pProgBaseName, basename_len + 1);
    (*env)->ReleaseByteArrayElements(env, prog, (jbyte *)pProg, JNI_ABORT);

    if(strcmp(prog_basename, "xdg-open") == 0) {
        jbyte* elements = (*env)->GetByteArrayElements(env, argBlock, NULL);
        openLink((const char*) elements);
        (*env)->ReleaseByteArrayElements(env, argBlock, elements, JNI_ABORT);
        return 0;
    }else if(strcmp(prog_basename, "ffmpeg") == 0) {
        if(ffmpeg_path != NULL) {
            // dirname() may modify its input. Use a copy so ffmpeg_path remains
            // the full executable path passed to forkAndExec below.
            char* ffmpeg_dir_path = strdup(ffmpeg_path);
            if(ffmpeg_dir_path != NULL) {
                const char* ffmpeg_dir = dirname(ffmpeg_dir_path);
                replaceLibPathInEnvBlock(env, &envBlock, &envc, ffmpeg_dir);
                free(ffmpeg_dir_path);
                prog = stringToBytes(env, ffmpeg_path);
                printf("exec hooks: launching FFmpeg from plugin path\\n");
            } else {
                printf("exec hooks: failed to copy FFmpeg plugin path\\n");
            }
        } else {
            printf("exec hooks: FFmpeg plugin path is not configured\\n");
        }
    }
    return orig_ProcessImpl_forkAndExec(env, process, mode, helperpath, prog, argBlock, argc, envBlock, envc, dir, std_fds, redirectErrorStream);
}

// Hook the forkAndExec method in the Java runtime for custom executable overriding.
void hookExec(JNIEnv *env) {
    void* libjava = dlopen("libjava.so", RTLD_NOLOAD);
    if(libjava == NULL) {
        printf("Failed to register forkAndExec: libjava not found\\n");
        return;
    }
    jclass hookClass;
    orig_ProcessImpl_forkAndExec = dlsym(libjava, "Java_java_lang_UNIXProcess_forkAndExec");
    if (!orig_ProcessImpl_forkAndExec) {
        orig_ProcessImpl_forkAndExec = dlsym(libjava, "Java_java_lang_ProcessImpl_forkAndExec");
        hookClass = (*env)->FindClass(env, "java/lang/ProcessImpl");
    } else {
        hookClass = (*env)->FindClass(env, "java/lang/UNIXProcess");
    }
    if(hookClass == NULL || orig_ProcessImpl_forkAndExec == NULL) {
        if((*env)->ExceptionCheck(env)) {
            (*env)->ExceptionDescribe(env);
            (*env)->ExceptionClear(env);
        }
        printf("Failed to locate forkAndExec implementation\\n");
        return;
    }
    JNINativeMethod methods[] = {
            {"forkAndExec", "(I[B[B[BI[BI[B[IZ)I", (void *)&hooked_ProcessImpl_forkAndExec}
    };
    (*env)->RegisterNatives(env, hookClass, methods, 1);
    if((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
    }else {
        printf("Registered forkAndExec\\n");
    }
}

JNIEXPORT void JNICALL
Java_git_artdeell_mojo_utils_JREUtils_setFfmpegPath(JNIEnv *env, jclass clazz, jstring path) {
    save_jvm_string(env, path, &ffmpeg_path);
    if(ffmpeg_path) printf("exec hooks: configured FFmpeg plugin path\\n");
}
