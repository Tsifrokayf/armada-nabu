#define _GNU_SOURCE
#include <dlfcn.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * libnabu-mango-shim.so — Lightweight LD_PRELOAD sensor bridge for MangoHud
 * (mangoapp) on Xiaomi Pad 5 (SM8150 / Adreno 640 / PM8150B mainline Linux).
 *
 * Fixes three upstream MangoHud 0.8.x hardcodes without modifying /usr/bin/mangoapp:
 *  1. GPU devfreq clock: MangoHud init_kgsl() only probes 5900000.gpu and
 *     3d00000.gpu; SM8150 Adreno 640 lives at /sys/class/devfreq/2c00000.gpu.
 *  2. Battery telemetry: MangoHud battery.cpp only probes BAT* and
 *     /sys/class/power_supply/battery; SM8150 mainline exposes qcom-battery.
 *  3. CPU temp sensor: MangoHud matches cpu\d*_thermal (picking LITTLE cpu3)
 *     and misses cpu7_bottom_thermal (2.96 GHz Prime core). Redirect cpu3's
 *     hwmon temp1_input to cpu7_bottom_thermal (or cpu7_top_thermal).
 */

static const char *GPU_SRC = "/sys/class/devfreq/3d00000.gpu";
static const char *GPU_DST = "/sys/class/devfreq/2c00000.gpu";

static const char *BAT_SRC = "/sys/class/power_supply/battery";
static const char *BAT_DST = "/sys/class/power_supply/qcom-battery";

static char g_cpu3_hwmon_class[PATH_MAX];
static char g_cpu3_hwmon_real[PATH_MAX];
static char g_cpu7_temp_path[PATH_MAX];
static int g_initialized = 0;

static int (*real_open)(const char *, int, ...) = NULL;
static int (*real_open64)(const char *, int, ...) = NULL;
static int (*real_openat)(int, const char *, int, ...) = NULL;
static int (*real_openat64)(int, const char *, int, ...) = NULL;
static FILE *(*real_fopen)(const char *, const char *) = NULL;
static FILE *(*real_fopen64)(const char *, const char *) = NULL;
static DIR *(*real_opendir)(const char *) = NULL;
static int (*real_stat)(const char *, struct stat *) = NULL;
static int (*real_stat64)(const char *, struct stat64 *) = NULL;
static int (*real_lstat)(const char *, struct stat *) = NULL;
static int (*real_lstat64)(const char *, struct stat64 *) = NULL;
static int (*real_fstatat)(int, const char *, struct stat *, int) = NULL;
static int (*real_fstatat64)(int, const char *, struct stat64 *, int) = NULL;
static int (*real_access)(const char *, int) = NULL;
static int (*real_faccessat)(int, const char *, int, int) = NULL;
static ssize_t (*real_readlink)(const char *, char *, size_t) = NULL;

static void resolve_syms(void) {
    if (!real_open) real_open = dlsym(RTLD_NEXT, "open");
    if (!real_open64) real_open64 = dlsym(RTLD_NEXT, "open64");
    if (!real_openat) real_openat = dlsym(RTLD_NEXT, "openat");
    if (!real_openat64) real_openat64 = dlsym(RTLD_NEXT, "openat64");
    if (!real_fopen) real_fopen = dlsym(RTLD_NEXT, "fopen");
    if (!real_fopen64) real_fopen64 = dlsym(RTLD_NEXT, "fopen64");
    if (!real_opendir) real_opendir = dlsym(RTLD_NEXT, "opendir");
    if (!real_stat) real_stat = dlsym(RTLD_NEXT, "stat");
    if (!real_stat64) real_stat64 = dlsym(RTLD_NEXT, "stat64");
    if (!real_lstat) real_lstat = dlsym(RTLD_NEXT, "lstat");
    if (!real_lstat64) real_lstat64 = dlsym(RTLD_NEXT, "lstat64");
    if (!real_fstatat) real_fstatat = dlsym(RTLD_NEXT, "fstatat");
    if (!real_fstatat64) real_fstatat64 = dlsym(RTLD_NEXT, "fstatat64");
    if (!real_access) real_access = dlsym(RTLD_NEXT, "access");
    if (!real_faccessat) real_faccessat = dlsym(RTLD_NEXT, "faccessat");
    if (!real_readlink) real_readlink = dlsym(RTLD_NEXT, "readlink");
}

static bool read_small_file(const char *path, char *out, size_t cap) {
    if (!real_open) return false;
    int fd = real_open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t n = read(fd, out, cap - 1);
    close(fd);
    if (n <= 0) return false;
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) {
        out[--n] = '\0';
    }
    return n > 0;
}

__attribute__((constructor))
static void nabu_shim_init(void) {
    resolve_syms();
    if (g_initialized) return;
    g_initialized = 1;

    if (!real_opendir) return;
    DIR *d = real_opendir("/sys/class/hwmon");
    if (!d) return;

    char cpu7_top[PATH_MAX] = {0};
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "hwmon", 5) != 0) continue;
        char name_path[PATH_MAX];
        char name_buf[128];
        snprintf(name_path, sizeof(name_path), "/sys/class/hwmon/%s/name", ent->d_name);
        if (!read_small_file(name_path, name_buf, sizeof(name_buf))) continue;

        if (strcmp(name_buf, "cpu3_thermal") == 0) {
            snprintf(g_cpu3_hwmon_class, sizeof(g_cpu3_hwmon_class),
                     "/sys/class/hwmon/%s/temp1_input", ent->d_name);
            if (!realpath(g_cpu3_hwmon_class, g_cpu3_hwmon_real)) {
                g_cpu3_hwmon_real[0] = '\0';
            }
        } else if (strcmp(name_buf, "cpu7_bottom_thermal") == 0) {
            snprintf(g_cpu7_temp_path, sizeof(g_cpu7_temp_path),
                     "/sys/class/hwmon/%s/temp1_input", ent->d_name);
        } else if (strcmp(name_buf, "cpu7_top_thermal") == 0) {
            snprintf(cpu7_top, sizeof(cpu7_top),
                     "/sys/class/hwmon/%s/temp1_input", ent->d_name);
        }
    }
    closedir(d);

    if (g_cpu7_temp_path[0] == '\0' && cpu7_top[0] != '\0') {
        snprintf(g_cpu7_temp_path, sizeof(g_cpu7_temp_path), "%s", cpu7_top);
    }
}

static const char *rewrite_path(const char *path, char *buf, size_t cap) {
    if (!path || path[0] != '/') return path;

    /* Fast path: only /sys/... paths can ever match */
    if (strncmp(path, "/sys/", 5) != 0) return path;

    size_t gpu_len = strlen(GPU_SRC);
    if (strncmp(path, GPU_SRC, gpu_len) == 0 &&
        (path[gpu_len] == '\0' || path[gpu_len] == '/')) {
        snprintf(buf, cap, "%s%s", GPU_DST, path + gpu_len);
        return buf;
    }

    size_t bat_len = strlen(BAT_SRC);
    if (strncmp(path, BAT_SRC, bat_len) == 0 &&
        (path[bat_len] == '\0' || path[bat_len] == '/')) {
        snprintf(buf, cap, "%s%s", BAT_DST, path + bat_len);
        return buf;
    }

    if (g_cpu7_temp_path[0] != '\0') {
        if ((g_cpu3_hwmon_class[0] != '\0' && strcmp(path, g_cpu3_hwmon_class) == 0) ||
            (g_cpu3_hwmon_real[0] != '\0' && strcmp(path, g_cpu3_hwmon_real) == 0)) {
            return g_cpu7_temp_path;
        }
    }

    return path;
}

int open(const char *pathname, int flags, ...) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    if (flags & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, flags);
        mode_t mode = (mode_t)va_arg(ap, int);
        va_end(ap);
        return real_open(p, flags, mode);
    }
    return real_open(p, flags);
}

int open64(const char *pathname, int flags, ...) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    int (*fn)(const char *, int, ...) = real_open64 ? real_open64 : real_open;
    if (flags & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, flags);
        mode_t mode = (mode_t)va_arg(ap, int);
        va_end(ap);
        return fn(p, flags, mode);
    }
    return fn(p, flags);
}

int openat(int dirfd, const char *pathname, int flags, ...) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    if (flags & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, flags);
        mode_t mode = (mode_t)va_arg(ap, int);
        va_end(ap);
        return real_openat(dirfd, p, flags, mode);
    }
    return real_openat(dirfd, p, flags);
}

int openat64(int dirfd, const char *pathname, int flags, ...) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    int (*fn)(int, const char *, int, ...) = real_openat64 ? real_openat64 : real_openat;
    if (flags & (O_CREAT | O_TMPFILE)) {
        va_list ap;
        va_start(ap, flags);
        mode_t mode = (mode_t)va_arg(ap, int);
        va_end(ap);
        return fn(dirfd, p, flags, mode);
    }
    return fn(dirfd, p, flags);
}

FILE *fopen(const char *pathname, const char *mode) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    return real_fopen(p, mode);
}

FILE *fopen64(const char *pathname, const char *mode) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    FILE *(*fn)(const char *, const char *) = real_fopen64 ? real_fopen64 : real_fopen;
    return fn(p, mode);
}

DIR *opendir(const char *name) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(name, buf, sizeof(buf));
    return real_opendir(p);
}

int stat(const char *pathname, struct stat *statbuf) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    return real_stat(p, statbuf);
}

int stat64(const char *pathname, struct stat64 *statbuf) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    return real_stat64(p, statbuf);
}

int lstat(const char *pathname, struct stat *statbuf) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    return real_lstat(p, statbuf);
}

int lstat64(const char *pathname, struct stat64 *statbuf) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    return real_lstat64(p, statbuf);
}

int fstatat(int dirfd, const char *pathname, struct stat *statbuf, int flags) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    return real_fstatat(dirfd, p, statbuf, flags);
}

int fstatat64(int dirfd, const char *pathname, struct stat64 *statbuf, int flags) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    return real_fstatat64(dirfd, p, statbuf, flags);
}

int access(const char *pathname, int mode) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    return real_access(p, mode);
}

int faccessat(int dirfd, const char *pathname, int mode, int flags) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    return real_faccessat(dirfd, p, mode, flags);
}

ssize_t readlink(const char *pathname, char *out, size_t bufsiz) {
    resolve_syms();
    char buf[PATH_MAX];
    const char *p = rewrite_path(pathname, buf, sizeof(buf));
    return real_readlink(p, out, bufsiz);
}
