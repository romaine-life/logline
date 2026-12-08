// logline's own pieces: its calls into the OS (os.c, the one file that makes them; Nelson's
// exception to kb c-world-platforms, 2026-12-08), and what its tests reach below the public
// calls. Every file of src/ includes it first, so POSIX's names are declared before any system
// header is read: the component compiles as one unit.
#ifndef LOGLINE_OS_H
#define LOGLINE_OS_H

#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L // NOLINT(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp): POSIX 2008, under -std=c23
#endif

#include "logline.h"

// ---- os.c ----

uint32_t logline_os_pid(void);
// Now, with the local zone's offset at that moment.
struct logline_time logline_os_now(void);
// The environment variable's value appended to out (UTF-8); false when it is unset.
bool logline_os_env(const char *name, struct buf *out);
// The folder logs go under: %LOCALAPPDATA% on Windows, else $XDG_CACHE_HOME (when set and not
// empty) or $HOME/.cache. Appended to out; false when there is none.
bool logline_os_cache_dir(struct buf *out);
// The path separator: '\\' on Windows, '/' elsewhere.
char logline_os_separator(void);
// Whether c separates a path's parts ('\\' and '/' on Windows, '/' elsewhere).
bool logline_os_is_separator(char c);
// The file's size, when it can be read.
bool logline_os_size(str path, uint64_t *size);
// Moves from to to, replacing what is there.
bool logline_os_rename(str from, str to);
// Makes the folder and those above it.
bool logline_os_make_dirs(str path);
// Appends bytes to the file, making it when it isn't there.
bool logline_os_append(str path, str bytes);

// For the tests: a folder for temporary files (appended to out), a file's bytes (appended to
// out), a file written whole, and a folder removed with everything in it.
bool logline_os_temp_dir(struct buf *out);
bool logline_os_read(str path, struct buf *out);
bool logline_os_write(str path, str bytes);
void logline_os_remove_tree(str path);

// ---- logline.c, for its tests ----

// An RFC 3339 time with any fraction (chrono's parse_from_rfc3339).
bool logline_parse_rfc3339(str s, struct logline_time *t);
// Whether two times are the same moment (the Rust's DateTime ==, which ignores the offset).
bool logline_time_eq(struct logline_time a, struct logline_time b);

#endif
