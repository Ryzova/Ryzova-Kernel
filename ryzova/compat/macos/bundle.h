/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef MAC_BUNDLE_H
#define MAC_BUNDLE_H

enum { PlistLimit = 64*1024, NameLimit = 255 };

/* The caller reserves one spare byte after the plist and NameLimit+1
 * bytes for the result. A nonzero return is a static diagnostic. */
const char *mac_bundle_name(char *data, unsigned bytes, char *name);

#ifdef MAC_PLAN9
/* Replace the open bundle directory with the checked image or fail. */
void mac_bundle_select(char *path, int fd, Dir *root);
#else
/* POSIX host. Return an owned, read-only regular file descriptor for a
 * direct image or the declared executable of a .app directory. On failure
 * return -1 and set *error to a static diagnostic. No guest grants. */
int mac_bundle_open(const char *path, const char **error);
#endif

#endif
