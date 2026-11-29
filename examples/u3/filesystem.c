/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_SOURCE 1
#include <errno.h>
#include <stdio.h>
#include <string.h>
#ifdef RYZOVA_APE
#define inline
#endif
#include <windows.h>

#ifdef _WIN32
#define PATH L"work/\u0dc3\u0dd2\u0d82\u0dc4\u0dbd.txt"
#define OPEN_WRITE() _wfopen(PATH, L"wb")
#define OPEN_READ() _wfopen(PATH, L"rb")
#define UNLINK() _wremove(PATH)
#else
#define PATH "work/සිංහල.txt"
#define OPEN_WRITE() fopen(PATH, "wb")
#define OPEN_READ() fopen(PATH, "rb")
#define UNLINK() remove(PATH)
#endif

static int failed(int step)
{
    fprintf(stderr, "U3 failed operation %d: errno %d (%s)\n", step, errno, strerror(errno));
    return step;
}

int main(void)
{
    const char payload[] = "Ryzova\n";
    char data[sizeof payload];
    FILE *f;
    size_t n;
    if (!CreateDirectoryA("work", NULL)) return failed(1);
    if (CreateDirectoryA("work", NULL)) return failed(2);
#ifdef _WIN32
    if (GetLastError() != ERROR_ALREADY_EXISTS) return failed(3);
#else
    if (errno != EEXIST) return failed(3);
#endif
    f = OPEN_WRITE();
    if (!f || fwrite(payload, 1, sizeof payload - 1, f) != sizeof payload - 1 || fclose(f)) return failed(4);
    if (RemoveDirectoryA("work")) return failed(5);
#ifdef _WIN32
    if (GetLastError() != ERROR_DIR_NOT_EMPTY) return failed(6);
#else
    if (errno != ENOTEMPTY && errno != EEXIST) return failed(6);
#endif
    f = OPEN_READ();
    if (!f) return failed(7);
    n = fread(data, 1, sizeof data, f);
    if (ferror(f) || fclose(f) || n != sizeof payload - 1 || memcmp(data, payload, n)) return failed(8);
    if (UNLINK()) return failed(9);
    f = OPEN_READ();
    if (f || errno != ENOENT) return failed(10);
    if (!RemoveDirectoryA("work")) return failed(11);
    puts("U3_DIRECTORY_EXISTS");
    puts("U3_DIRECTORY_NOT_EMPTY");
    puts("U3_FILE_NOT_FOUND");
    printf("U3_BYTES");
    for (n = 0; n < sizeof payload - 1; n++) printf(" %02x", (unsigned char)data[n]);
    puts("");
    return 0;
}
