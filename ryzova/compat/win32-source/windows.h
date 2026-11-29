/* Phase 5C source compatibility for narrow, relative POSIX-style paths. */
#ifndef RYZ_WIN32_SOURCE_WINDOWS_H
#define RYZ_WIN32_SOURCE_WINDOWS_H
#include <sys/stat.h>
#include <unistd.h>
#include <stddef.h>
#include <errno.h>
#include <string.h>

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
    }
#endif
    return 0;
}
#endif
