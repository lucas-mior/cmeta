// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#define CBASE_IMPLEMENT
#include "cbase.h"

/* Versioned, host-local records. All fields have the same representation. */
typedef struct Snapshot {
    uint64 version;
    uint64 destination;
    uint64 inputs;
    uint64 checksum;
} Snapshot;

typedef struct FileStamp {
    uint64 size;
    uint64 seconds;
    uint64 nanoseconds;
    uint64 content;
} FileStamp;

static void
append_argument(String *bytes, char *argument) {
    int32 len = strlen32(argument);
    str_append(bytes, (char *)&len, SIZEOF(len));
    str_append(bytes, argument, len);
}

static int
file_stamp(char *path, FileStamp *stamp) {
    struct stat info;
    char buffer[65536];
    FILE *file;

    if (stat(path, &info) < 0) {
        return -errno;
    }
    if (!S_ISREG(info.st_mode)) {
        return -EINVAL;
    }
    if ((file = fopen(path, "rb")) == NULL) {
        return -errno;
    }
    stamp->size = (uint64)info.st_size;
    stamp->seconds = (uint64)info.st_mtime;
#if OS_MAC
    stamp->nanoseconds = (uint64)info.st_mtimespec.tv_nsec;
#elif OS_UNIX
    stamp->nanoseconds = (uint64)info.st_mtim.tv_nsec;
#endif
    for (;;) {
        int64 count = fread64(buffer, 1, SIZEOF(buffer), file);
        if (count > 0) {
            stamp->content = rapidhash_withSeed(buffer, count, stamp->content);
        }
        if (count < SIZEOF(buffer)) {
            break;
        }
    }
    bool failed = ferror(file) != 0;
    if (fclose(file) != 0 || failed) {
        return -EIO;
    }
    return 0;
}

/* Resolve the parent even when a target or state file does not exist yet. */
static bool
resolve_destination(char *path, char *resolved) {
#if OS_WINDOWS
    return _fullpath(resolved, path, PATH_MAX) != NULL;
#else
    char *slash = strrchr(path, '/');
    char *name = slash ? slash + 1 : path;
    char parent[PATH_MAX];
    int64 len = slash ? slash - path : 0;

    if (len >= SIZEOF(parent)) {
        return false;
    }
    memcpy64(parent, path, len);
    parent[len] = '\0';
    if (!realpath(len ? parent : (slash ? "/" : "."), resolved)) {
        return false;
    }
    len = strlen32(resolved);
    if (len + strlen32(name) + 2 > PATH_MAX) {
        return false;
    }
    if (resolved[len - 1] != '/') {
        resolved[len++] = '/';
    }
    memcpy64(resolved + len, name, strlen32(name) + 1);
    return true;
#endif
}

static bool
same_path(char *left, char *right) {
    struct stat a;
    struct stat b;
    char first[PATH_MAX];
    char second[PATH_MAX];
    if (strequal(left, right)
        || (stat(left, &a) == 0 && stat(right, &b) == 0 && a.st_ino != 0
            && a.st_dev == b.st_dev && a.st_ino == b.st_ino)) {
        return true;
    }
    if (!resolve_destination(left, first)
        || !resolve_destination(right, second)) {
        return false;
    }
#if OS_WINDOWS
    return _stricmp(first, second) == 0;
#else
    return strequal(first, second);
#endif
}

static int
publish(char *path, void *bytes, int32 size) {
    String temp = {0};
    str_printf(&temp, "%s.XXXXXX", path);
    int fd = cbase_mkstemps(temp.data, 0);
    if (fd < 0) {
        return -errno;
    }
    int status = 0;
    if (write64(fd, bytes, size) != size) {
        status = -EIO;
    }
    if (XCLOSE(&fd, temp.data) < 0) {
        status = -EIO;
    }
    #if OS_WINDOWS
    if (status == 0
        && !MoveFileExA(temp.data, path, MOVEFILE_REPLACE_EXISTING)) {
        windows_set_errno(GetLastError());
        status = -errno;
    }
#else
    if (status == 0 && rename(temp.data, path) != 0) {
        status = -errno;
    }
#endif
    if (status < 0) {
        cbase_unlink(temp.data);
    }
    str_free(&temp);
    return status;
}

int
main(int argc, char **argv) {
    char *target = NULL;
    char *pending = NULL;
    char *state = NULL;
    String state_name = {0};
    String args = {0};
    Snapshot snapshot = {.version = 1};
    struct {
        Snapshot snapshot;
        FileStamp output;
    } complete = {0};
    bool record = argc >= 2 && strequal(argv[1], "record");

    if (!record && (argc < 2 || !strequal(argv[1], "check"))) {
        goto usage;
    }
    for (int i = 2; i < argc; i += 2) {
        if (i + 1 >= argc) {
            goto usage;
        }
        char *option = argv[i];
        char *value = argv[i + 1];
        if (strequal(option, "--target") && !target) {
            target = value;
        } else if (strequal(option, "--pending") && !pending) {
            pending = value;
        } else if (strequal(option, "--state") && !state) {
            state = value;
        } else if (record || !(strequal(option, "--dep")
                               || strequal(option, "--key"))) {
            goto usage;
        }
    }
    if (!target || !*target || !pending || !*pending || (state && !*state)) {
        goto usage;
    }
    if (!state) {
        str_printf(&state_name, "%s.cdepends", target);
        state = state_name.data;
    }
    if (same_path(target, pending) || same_path(target, state)
        || same_path(pending, state)) {
        goto usage;
    }
    char cwd[PATH_MAX];
    if (!cbase_getcwd(cwd, SIZEOF(cwd))) {
        error("Cannot resolve working directory: %s\n", strerror(errno));
        return 2;
    }
    append_argument(&args, cwd);
    append_argument(&args, target);
    append_argument(&args, state);
    snapshot.destination = rapidhash(args.data, args.len);
    for (int i = 2; i < argc; i += 2) {
        char *value = argv[i + 1];
        if (!strequal(argv[i], "--dep") && !strequal(argv[i], "--key")) {
            continue;
        }
        append_argument(&args, argv[i]);
        append_argument(&args, value);
        if (strequal(argv[i], "--dep")) {
            FileStamp stamp = {0};
            if (same_path(value, state) || same_path(value, pending)
                || same_path(value, target)) {
                goto usage;
            }
            int status = file_stamp(value, &stamp);
            if (status < 0) {
                error("%s: %s\n", value, strerror(-status));
                return 2;
            }
            str_append(&args, (char *)&stamp, SIZEOF(stamp));
        }
    }
    snapshot.inputs = rapidhash(args.data, args.len);
    snapshot.checksum = rapidhash(&snapshot, offsetof(Snapshot, checksum));
    complete.snapshot = snapshot;
    int status = file_stamp(target, &complete.output);
    bool missing = status == -ENOENT;
    if (status < 0 && (record || !missing)) {
        error("%s: %s\n", target, strerror(-status));
        return 2;
    }
    char *path = record ? pending : state;
    FILE *file = fopen(path, "rb");
    bool matches = false;
    if (file) {
        char bytes[sizeof(complete) + 1];
        int64 size = fread64(bytes, 1, SIZEOF(bytes), file);
        bool failed = ferror(file) != 0;
        if (fclose(file) != 0 || failed) {
            error("Cannot read %s\n", path);
            return 2;
        }
        if (record && size == SIZEOF(snapshot)) {
            memcpy(&snapshot, bytes, sizeof(snapshot));
            matches = snapshot.version == complete.snapshot.version
                      && snapshot.destination == complete.snapshot.destination
                      && snapshot.checksum == rapidhash(&snapshot,
                                                offsetof(Snapshot, checksum));
            complete.snapshot = snapshot;
        } else if (!record && !missing && size == SIZEOF(complete)) {
            matches = memcmp(bytes, &complete, sizeof(complete)) == 0;
        }
    } else if (errno != ENOENT || record) {
        error("%s: %s\n", path, strerror(errno));
        return 2;
    }
    if (record) {
        if (!matches) {
            error("Invalid pending snapshot: %s\n", pending);
            return 2;
        }
        status = publish(state, &complete, SIZEOF(complete));
        if (status == 0 && cbase_unlink(pending) != 0) {
            status = -errno;
        }
    } else if (!matches) {
        status = publish(pending, &snapshot, SIZEOF(snapshot));
        if (status == 0 && cbase_unlink(state) != 0 && errno != ENOENT) {
            status = -errno;
        }
    }
    if (status < 0) {
        error("Cannot update cdepends snapshot: %s\n", strerror(-status));
        return 2;
    }
    if (!record) {
        puts(matches ? "current" : "stale");
    }
    return 0;

usage:
    error("usage: cdepends check|record --target OUT --pending FILE "
          "[--state FILE]\n"
          "       check also accepts repeated --dep FILE and --key VALUE\n");
    return 2;
}
