/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef MAC_BUNDLE_H
#define MAC_BUNDLE_H

/* POSIX host. Return an owned, read-only regular file descriptor for a
 * direct image or the declared executable of a .app directory. On failure
 * return -1 and set *error to a static diagnostic. No guest grants. */
int mac_bundle_open(const char *path, const char **error);

#endif
