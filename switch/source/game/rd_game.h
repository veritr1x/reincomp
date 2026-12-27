/* rd_game.h -- THE place for what identifies the supported game build and where its files
 * live. Everything else (C and tools/game.py) takes these values from here.
 *
 * Both supported releases are arm64-v8a 3.7.1 (build 152). Their package
 * names, engine sites, game addresses and data directories are distinct.
 * MIT (see LICENSE). */
#ifndef RD_GAME_H
#define RD_GAME_H

#define RD_STR_(x) #x
#define RD_STR(x)  RD_STR_(x)
/* RD_STR of a numeric macro, as an expression. Unlike RD_STR, an undefined (e.g. not
 * included) macro is a compile error instead of silently becoming its own name. */
#define RD_NUM_STR(x) ((void)(x), RD_STR(x))

/* ---- game build ---------------------------------------------------------------------- */
#ifdef NIER_JP
#define RD_GAME_REGION         "jp"
#define RD_GAME_PACKAGE        "com.square_enix.android_googleplay.nierspjp"
#define RD_PACKAGE_FOLDER      "BunkerJP"
#else
#define RD_GAME_REGION         "global"
#define RD_GAME_PACKAGE        "com.square_enix.android_googleplay.nierspww"
#define RD_PACKAGE_FOLDER      "BunkerGlobal"
#endif
#define RD_GAME_VERSION_NAME   "3.7.1"
#define RD_GAME_VERSION_CODE   152
/* AndroidManifest meta-data "unity.build-id". libunity mounts the OBB only if it contains the
 * marker entry assets/<build-id> (rd_meta.c serves this value to Unity). */
#define RD_GAME_UNITY_BUILD_ID "453c06d8-54c4-4943-9c0c-7d1675d84689"
#define RD_UNITY_VERSION       "2019.4.29f1"

/* ---- files on the SD card ------------------------------------------------------------- */
/* The game folder == the .nro's folder. Unity sees it without the "sdmc:" device prefix
 * (managed_path in libc_shim.c), so keep it absolute. */
#ifdef NIER_STANDALONE
#define RD_GAME_HOME_DIR       "/switch/" RD_PACKAGE_FOLDER
#define RD_BUNKER_OFFSET       32000
#else
#define RD_GAME_HOME_DIR       "/switch/nier_nx"
#endif
#define RD_GAME_HOME           "sdmc:" RD_GAME_HOME_DIR

/* Copied from the user's game files by tools/stage_sd.py: */
#define RD_LIB_MAIN            "libmain.so"
#define RD_LIB_UNITY           "libunity.so"
#define RD_LIB_IL2CPP          "libil2cpp.so"
#define RD_LIB_GRPC            "libgrpc_csharp_ext.so"   /* optional: online play */
#define RD_LIB_FASTAES         "libFastAES.so"           /* optional: AES for downloaded assets */
#define RD_BASE_APK_NAME       "base.apk"     /* the APK itself (Unity + AssetManager read it as ZIP) */
/* getObbDir()/main.<versionCode>.<package>.obb, getObbDir() == RD_GAME_HOME */
#define RD_GAME_OBB_NAME       "main." RD_STR(RD_GAME_VERSION_CODE) "." RD_GAME_PACKAGE ".obb"

/* Written by the loader / the game at run time: */
#define RD_CONFIG_FILE         "config.txt"   /* settings (rd_settings.c) */
#define RD_PREFS_FILE          "prefs.kv"     /* PlayerPrefs store (unity_jni.c) */
#define RD_LOG_FILE            "debug.log"
#define RD_LOG_PATH            RD_GAME_HOME "/" RD_LOG_FILE
/* Unity copies its il2cpp data (global-metadata.dat, mono etc/) here from the APK on every
 * launch, deleting the old copy first (libunity, after loading libil2cpp). */
#define RD_IL2CPP_DATA_DIR     "il2cpp"
#define RD_IL2CPP_METADATA     "Metadata/global-metadata.dat"   /* in RD_IL2CPP_DATA_DIR */
/* fast_boot: written into RD_IL2CPP_DATA_DIR after a complete copy (rd_il2cppcopy.h). */
#define RD_IL2CPP_STAMP_FILE   ".realdrift_nx-copied"
/* archive_cache: the launch prefetch of small archive reads (rd_readlog.h), written once. */
#define RD_READLOG_FILE        ".realdrift_nx-reads"

#endif
