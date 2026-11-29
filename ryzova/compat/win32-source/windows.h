/* Phase 5C source compatibility for narrow, relative POSIX-style paths. */
#ifndef RYZ_WIN32_SOURCE_WINDOWS_H
#define RYZ_WIN32_SOURCE_WINDOWS_H
#include <sys/stat.h>
#include <unistd.h>
#include <stddef.h>
#include <errno.h>
#include <string.h>
#ifdef EPLAN9
#include <dirent.h>
#endif

static inline int CreateDirectoryA(const char *path, const void *security)
{
    return path && !security && mkdir(path, 0777) == 0;
}

static inline int RemoveDirectoryA(const char *path)
{
    if (!path) return 0;
    if (rmdir(path) == 0) return 1;
#ifdef EPLAN9
    if (errno == EPLAN9) {
        const char *detail = strerror(errno);
        if (!strcmp(detail, "has children") || !strcmp(detail, "directory is not empty"))
            errno = ENOTEMPTY;
        else if (!strcmp(detail, "invalid operation")) {
            /* hjfs gives this reason for several operations. Confirm the
             * directory contains an entry before translating it. */
            DIR *dir;
            struct dirent *entry;
            int nonempty = 0;
            dir = opendir(path);
            if (dir) {
                while ((entry = readdir(dir)) != NULL) {
                    if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) {
                        nonempty = 1;
                        break;
                    }
                }
                closedir(dir);
            }
            errno = nonempty ? ENOTEMPTY : EPLAN9;
            if (!nonempty) strcpy(strerror(EPLAN9), "invalid operation");
        }
    }
#endif
    return 0;
}
#endif
