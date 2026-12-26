// Darwin's calls take an offset and options; guest names live in the "user." space on Linux.
#pragma once
#include_next <sys/xattr.h>
#include "apple_compat.h"
#define XATTR_NOFOLLOW 1
ssize_t compat_getxattr(const char *p, const char *n, void *v, size_t z, uint32_t pos, int o); int compat_setxattr(const char *p, const char *n, const void *v, size_t z, uint32_t pos, int o); int compat_removexattr(const char *p, const char *n, int o);
#define getxattr compat_getxattr
#define setxattr compat_setxattr
#define removexattr compat_removexattr
