#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise staged mod changes with an isolated, zero-available-space probe."""
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

SHIM = r"""
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <sys/statvfs.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
static int failing(void) {
    const char *enabled = getenv("GM_MOD_TEST_ENOSPC");
    if (!enabled || enabled[0] != '1') return 0;
    setenv("GM_MOD_TEST_SPACE_SEEN", "1", 1);
    return 1;
}
static int marker_failure(const char *path) {
    const char *enabled = getenv("GM_MOD_TEST_MARKER_REMOVE_FAIL");
    const char *leaf = strrchr(path, '/');
    leaf = leaf ? leaf + 1 : path;
    if (!enabled || enabled[0] != '1' || strlen(leaf) != 30 || strncmp(leaf, "clone-", 6)) return 0;
    setenv("GM_MOD_TEST_MARKER_SEEN", "1", 1);
    errno = EACCES;
    return 1;
}
int remove(const char *path) {
    static int (*real)(const char *);
    if (marker_failure(path)) return -1;
    if (!real) real = dlsym(RTLD_NEXT, "remove");
    return real(path);
}
int unlink(const char *path) {
    static int (*real)(const char *);
    if (marker_failure(path)) return -1;
    if (!real) real = dlsym(RTLD_NEXT, "unlink");
    return real(path);
}
int statvfs(const char *path, struct statvfs *out) {
    static int (*real)(const char *, struct statvfs *);
    if (!real) real = dlsym(RTLD_NEXT, "statvfs");
    int result = real(path, out);
    if (!result && failing()) out->f_bavail = out->f_bfree = 0;
    return result;
}
int statvfs64(const char *path, struct statvfs64 *out) {
    static int (*real)(const char *, struct statvfs64 *);
    if (!real) real = dlsym(RTLD_NEXT, "statvfs64");
    int result = real(path, out);
    if (!result && failing()) out->f_bavail = out->f_bfree = 0;
    return result;
}
"""


def main():
    if not sys.platform.startswith("linux"):
        print("SKIP: the disposable space-probe shim requires Linux")
        return 77
    if len(sys.argv) < 2:
        print("usage: run_mod_enospc_check.py test_modmanager [C compiler]", file=sys.stderr)
        return 2
    with tempfile.TemporaryDirectory(prefix="gm-mod-space-") as scratch:
        source = pathlib.Path(scratch, "space.c")
        shim = pathlib.Path(scratch, "space.so")
        source.write_text(SHIM)
        compiler = shlex.split(sys.argv[2] if len(sys.argv) > 2 else os.environ.get("CC", "cc"))
        subprocess.run([*compiler, "-shared", "-fPIC", str(source), "-ldl", "-o", str(shim)], check=True)
        env = os.environ.copy()
        # A dynamically linked AddressSanitizer must load before our space probe.
        preload = [str(shim)]
        if shutil.which("readelf"):
            dynamic = subprocess.check_output(["readelf", "-d", sys.argv[1]])
            sanitizer = re.search(rb"\[(lib(?:asan|clang_rt\.asan[-\w]*)\.so[.\d]*)\]", dynamic)
            if sanitizer:
                preload.insert(0, sanitizer.group(1).decode("ascii"))
        env["LD_PRELOAD"] = ":".join(preload)
        env["GM_MOD_SPACE_SHIM"] = "1"
        return subprocess.run([sys.argv[1], "--enospc"], env=env).returncode


if __name__ == "__main__":
    sys.exit(main())
