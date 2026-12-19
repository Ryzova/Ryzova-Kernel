/* SPDX-License-Identifier: GPL-3.0-only */
/* Real static musl startup, allocator, string operations and comparison sort. */
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <unistd.h>

static int compare(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

int main(int argc, char **argv)
{
    char **words;
    int i;

    if (getauxval(AT_PAGESZ) != 4096 || !getauxval(AT_ENTRY) ||
        !getauxval(AT_PHDR) || !getauxval(AT_PHNUM) || getauxval(AT_PHENT) != 56 ||
        getauxval(AT_UID) != getuid() || getauxval(AT_GID) != getgid())
        return 2;
    words = calloc(argc, sizeof *words);
    if (!words) return 3;
    for (i = 1; i < argc; i++) {
        words[i-1] = strdup(argv[i]);
        if (!words[i-1]) return 4;
    }
    qsort(words, argc-1, sizeof *words, compare);
    for (i = 0; i < argc-1; i++) {
        size_t n = strlen(words[i]);
        if (write(1, words[i], n) != (ssize_t)n || write(1, "\n", 1) != 1) return 5;
        free(words[i]);
    }
    free(words);
    return 0;
}
