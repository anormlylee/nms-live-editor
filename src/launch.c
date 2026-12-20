// 启动程序：Steam 启动项指向它，由它备份存档、加载修改模块，再原样启动游戏。
// 任何一步不满足条件，都退回为“不带模块正常启动”，绝不挡住进游戏。
#include <copyfile.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <removefile.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define KEEP_BACKUPS 20
static FILE *logf_;

static void say(const char *fmt, ...) {
    va_list ap;
    if (!logf_) return;
    va_start(ap, fmt); vfprintf(logf_, fmt, ap); va_end(ap);
    fputc('\n', logf_); fflush(logf_);
}

// 备份目录名固定为 年月日-时分秒，只有完全符合这个格式的才会参与清理
static int is_backup(const struct dirent *d) {
    if (strlen(d->d_name) != 15) return 0;
    for (int i = 0; i < 15; i++)
        if (i == 8 ? d->d_name[i] != '-' : (d->d_name[i] < '0' || d->d_name[i] > '9')) return 0;
    return 1;
}

static int backup_saves(const char *root) {
    const char *src = getenv("NMS_LIVE_SAVES");
    char def[PATH_MAX], dir[PATH_MAX], dst[PATH_MAX], stamp[32];
    if (!src) {
        snprintf(def, sizeof def, "%s/Library/Application Support/HelloGames/NMS", getenv("HOME"));
        src = def;
    }
    struct stat st;
    if (stat(src, &st)) { say("没有存档目录，跳过备份"); return 0; }
    snprintf(dir, sizeof dir, "%s/backups", root);
    mkdir(dir, 0755);
    time_t t = time(NULL);
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", localtime(&t));
    snprintf(dst, sizeof dst, "%s/%s", dir, stamp);
    if (mkdir(dst, 0755)) { say("建备份目录失败：%s", strerror(errno)); return -1; }

    int copied = 0;
    DIR *d = opendir(src);
    if (!d) { say("读存档目录失败：%s", strerror(errno)); return -1; }
    for (struct dirent *e; (e = readdir(d));) {
        if (strncmp(e->d_name, "st_", 3)) continue;   // 只备份存档，不备份缓存和崩溃记录
        char a[PATH_MAX], b[PATH_MAX];
        snprintf(a, sizeof a, "%s/%s", src, e->d_name);
        snprintf(b, sizeof b, "%s/%s", dst, e->d_name);
        if (copyfile(a, b, NULL, COPYFILE_ALL | COPYFILE_RECURSIVE)) {
            say("备份 %s 失败：%s", e->d_name, strerror(errno));
            closedir(d);
            return -1;
        }
        copied++;
    }
    closedir(d);
    say("已备份 %d 个存档目录到 %s", copied, dst);

    struct dirent **list;
    int n = scandir(dir, &list, is_backup, alphasort);
    for (int i = 0; i < n; i++) {
        if (i < n - KEEP_BACKUPS) {
            char old[PATH_MAX];
            snprintf(old, sizeof old, "%s/%s", dir, list[i]->d_name);
            removefile_state_t s = NULL;
            removefile(old, s, REMOVEFILE_RECURSIVE);
            say("清理旧备份 %s", old);
        }
        free(list[i]);
    }
    if (n >= 0) free(list);
    return 0;
}

int main(int argc, char **argv) {
    char self[PATH_MAX], root[PATH_MAX], lib[PATH_MAX], target[PATH_MAX], path[PATH_MAX];
    uint32_t sz = sizeof self;
    _NSGetExecutablePath(self, &sz);
    if (!realpath(self, root)) strlcpy(root, self, sizeof root);
    *strrchr(root, '/') = 0;

    const char *home = getenv("HOME");
    snprintf(path, sizeof path, "%s/Library/Logs/nms-live-editor.log", home);
    const char *lp = getenv("NMS_LIVE_LOG");
    logf_ = fopen(lp ? lp : path, "a");
    time_t now = time(NULL);
    say("\n===== 启动程序 %s", strtok(ctime(&now), "\n"));
    for (int i = 0; i < argc; i++) say("参数[%d]=%s", i, argv[i]);

    char *fallback[] = {target, NULL}, **args = argc > 1 ? argv + 1 : fallback;
    if (argc > 1) {
        strlcpy(target, argv[1], sizeof target);
    } else {
        snprintf(target, sizeof target, "%s/Library/Application Support/Steam/steamapps/common/No Man's Sky/No Man's Sky.app", home);
        setenv("SteamAppId", "275850", 1);
        setenv("SteamGameId", "275850", 1);
    }
    size_t n = strlen(target);
    while (n > 1 && target[n - 1] == '/') target[--n] = 0;
    if (n > 4 && !strcmp(target + n - 4, ".app")) strlcat(target, "/Contents/MacOS/No Man's Sky", sizeof target);
    args[0] = target;

    snprintf(lib, sizeof lib, "%s/build/nmslive.dylib", root);
    if (getenv("NMS_LIVE_OFF")) {
        say("已要求停用模块，正常启动");
    } else if (!dlopen(lib, RTLD_NOW | RTLD_LOCAL)) {
        say("模块不可用，正常启动：%s", dlerror());
    } else if (backup_saves(root)) {
        say("备份没有成功，为安全起见不加载模块，正常启动");
    } else {
        const char *old = getenv("DYLD_INSERT_LIBRARIES");
        if (!old || !*old) old = getenv("STEAM_DYLD_INSERT_LIBRARIES");
        char *all = NULL;
        asprintf(&all, old && *old ? "%s:%s" : "%s", lib, old);
        setenv("DYLD_INSERT_LIBRARIES", all, 1);
        setenv("NMS_LIVE_ROOT", root, 1);
        say("加载设置=%s", all);
    }
    say("启动 %s", target);
    execv(target, args);
    say("启动失败：%s", strerror(errno));
    fprintf(stderr, "无法启动 %s：%s\n", target, strerror(errno));
    return 1;
}
