// house: os
// logline's calls into the OS, its one file that makes them (kb c-world-platforms, Nelson's
// exception of 2026-12-08: logline keeps its OS calls in one file of its own, as its Rust called
// the OS through std): the process id, the clock and the local zone's offset, the environment,
// and the log file's size, move, folder and append. Paths are UTF-8; on Windows they go to the OS
// as UTF-16.
#include "logline_os.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

// path as a zero-terminated UTF-16 string, grabbed from the heap; *count is what to drop.
static wchar_t *os_wide(str path, size_t *count) {
    int n = path.len == 0 ? 0 : MultiByteToWideChar(CP_UTF8, 0, path.ptr, (int)path.len, nullptr, 0);
    *count = (size_t)n + 1;
    wchar_t *w = ALLOC(alloc_heap(), wchar_t, *count);
    if (n > 0) {
        MultiByteToWideChar(CP_UTF8, 0, path.ptr, (int)path.len, w, n);
    }
    w[n] = L'\0';
    return w;
}

static void os_put_utf8(struct buf *out, const wchar_t *w, size_t len) {
    if (len == 0) {
        return;
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, w, (int)len, nullptr, 0, nullptr, nullptr);
    if (n <= 0) {
        return;
    }
    buf_reserve(out, (size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, w, (int)len, &out->ptr[out->len], n, nullptr, nullptr);
    out->len += (size_t)n;
}

uint32_t logline_os_pid(void) {
    return GetCurrentProcessId();
}

// 100-ns ticks between 1601-01-01 and 1970-01-01.
enum : uint64_t { os_epoch_ticks = 116444736000000000ULL };

static uint64_t os_ticks(FILETIME f) {
    return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime;
}

struct logline_time logline_os_now(void) {
    FILETIME utc;
    GetSystemTimePreciseAsFileTime(&utc);
    SYSTEMTIME u, l;
    FileTimeToSystemTime(&utc, &u);
    int32_t offset = 0;
    if (SystemTimeToTzSpecificLocalTime(nullptr, &u, &l)) {
        FILETIME local;
        SystemTimeToFileTime(&l, &local);
        // Both cut to the millisecond by SYSTEMTIME, so the difference is whole minutes.
        FILETIME whole;
        SystemTimeToFileTime(&u, &whole);
        offset = (int32_t)(((int64_t)os_ticks(local) - (int64_t)os_ticks(whole)) / 10000000);
    }
    uint64_t since = os_ticks(utc) - os_epoch_ticks;
    return (struct logline_time){
        .seconds = (int64_t)(since / 10000000), .nanos = (int32_t)(since % 10000000) * 100, .offset = offset};
}

bool logline_os_env(const char *name, struct buf *out) {
    size_t count;
    wchar_t *wname = os_wide(str_from(name), &count);
    DWORD n = GetEnvironmentVariableW(wname, nullptr, 0);
    bool found = n > 0;
    if (found) {
        wchar_t *value = ALLOC(alloc_heap(), wchar_t, n);
        DWORD got = GetEnvironmentVariableW(wname, value, n);
        os_put_utf8(out, value, got);
        ALLOC_DROP(alloc_heap(), value, n);
    }
    ALLOC_DROP(alloc_heap(), wname, count);
    return found;
}

bool logline_os_cache_dir(struct buf *out) {
    return logline_os_env("LOCALAPPDATA", out);
}

char logline_os_separator(void) {
    return '\\';
}

bool logline_os_is_separator(char c) {
    return c == '\\' || c == '/';
}

bool logline_os_size(str path, uint64_t *size) {
    size_t count;
    wchar_t *w = os_wide(path, &count);
    WIN32_FILE_ATTRIBUTE_DATA data;
    bool ok = GetFileAttributesExW(w, GetFileExInfoStandard, &data) != 0;
    ALLOC_DROP(alloc_heap(), w, count);
    if (ok) {
        *size = ((uint64_t)data.nFileSizeHigh << 32) | data.nFileSizeLow;
    }
    return ok;
}

bool logline_os_rename(str from, str to) {
    size_t fc, tc;
    wchar_t *f = os_wide(from, &fc), *t = os_wide(to, &tc);
    bool ok = MoveFileExW(f, t, MOVEFILE_REPLACE_EXISTING) != 0;
    ALLOC_DROP(alloc_heap(), t, tc);
    ALLOC_DROP(alloc_heap(), f, fc);
    return ok;
}

bool logline_os_make_dirs(str path) {
    size_t count;
    wchar_t *w = os_wide(path, &count);
    bool ok = true;
    for (size_t i = 1; i + 1 < count && ok; i++) {
        if ((w[i] == L'\\' || w[i] == L'/') && w[i - 1] != L':') {
            wchar_t keep = w[i];
            w[i] = L'\0';
            ok = CreateDirectoryW(w, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
            w[i] = keep;
        }
    }
    if (ok) {
        ok = CreateDirectoryW(w, nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
    }
    ALLOC_DROP(alloc_heap(), w, count);
    return ok;
}

static bool os_write(str path, str bytes, bool append) {
    size_t count;
    wchar_t *w = os_wide(path, &count);
    HANDLE f = CreateFileW(w, append ? FILE_APPEND_DATA : GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    ALLOC_DROP(alloc_heap(), w, count);
    if (f == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool ok = true;
    size_t done = 0;
    while (ok && done < bytes.len) {
        DWORD wrote = 0;
        size_t left = bytes.len - done;
        ok = WriteFile(f, &bytes.ptr[done], left > 0x40000000 ? 0x40000000 : (DWORD)left, &wrote, nullptr) != 0 &&
             wrote > 0;
        done += wrote;
    }
    CloseHandle(f);
    return ok;
}

bool logline_os_append(str path, str bytes) {
    return os_write(path, bytes, true);
}

bool logline_os_write(str path, str bytes) {
    return os_write(path, bytes, false);
}

bool logline_os_temp_dir(struct buf *out) {
    wchar_t w[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, w);
    if (n == 0 || n > MAX_PATH) {
        return false;
    }
    while (n > 0 && (w[n - 1] == L'\\' || w[n - 1] == L'/')) {
        n--;
    }
    os_put_utf8(out, w, n);
    return true;
}

bool logline_os_read(str path, struct buf *out) {
    size_t count;
    wchar_t *w = os_wide(path, &count);
    HANDLE f = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    ALLOC_DROP(alloc_heap(), w, count);
    if (f == INVALID_HANDLE_VALUE) {
        return false;
    }
    char chunk[65536];
    DWORD got;
    bool ok;
    while ((ok = ReadFile(f, chunk, sizeof chunk, &got, nullptr) != 0) && got > 0) {
        buf_put(out, (str){chunk, got});
    }
    CloseHandle(f);
    return ok;
}

static void os_remove_tree_w(wchar_t *dir, size_t len, size_t cap) {
    if (len + 3 >= cap) {
        return;
    }
    wcscpy(&dir[len], L"\\*");
    WIN32_FIND_DATAW found;
    HANDLE h = FindFirstFileW(dir, &found);
    dir[len] = L'\0';
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(found.cFileName, L".") == 0 || wcscmp(found.cFileName, L"..") == 0) {
                continue;
            }
            size_t name = wcslen(found.cFileName);
            if (len + 1 + name + 3 >= cap) {
                continue;
            }
            dir[len] = L'\\';
            wcscpy(&dir[len + 1], found.cFileName);
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
                (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
                os_remove_tree_w(dir, len + 1 + name, cap);
            } else {
                DeleteFileW(dir);
            }
            dir[len] = L'\0';
        } while (FindNextFileW(h, &found));
        FindClose(h);
    }
    RemoveDirectoryW(dir);
}

void logline_os_remove_tree(str path) {
    enum : size_t { cap = 32768 };
    wchar_t *dir = ALLOC(alloc_heap(), wchar_t, cap);
    int n = MultiByteToWideChar(CP_UTF8, 0, path.ptr, (int)path.len, dir, (int)cap - 1);
    if (n > 0) {
        dir[n] = L'\0';
        os_remove_tree_w(dir, (size_t)n, cap);
    }
    ALLOC_DROP(alloc_heap(), dir, cap);
}

#else // macOS and Linux

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// path as a zero-terminated string in tmp (emptied first).
static const char *os_z(str path, struct buf *tmp) {
    buf_clear(tmp);
    buf_put(tmp, path);
    buf_put_byte(tmp, '\0');
    return tmp->ptr;
}

uint32_t logline_os_pid(void) {
    return (uint32_t)getpid();
}

// The local zone's offset at a moment, from its local and UTC wall times: POSIX 2008 has no
// tm_gmtoff (glibc shows it only beside _DEFAULT_SOURCE, which the house refuses). The two dates
// are at most a day apart, so a year boundary between them is one day either way.
static int32_t os_offset(const struct tm *local, const struct tm *utc) {
    int days = local->tm_year != utc->tm_year ? (local->tm_year > utc->tm_year ? 1 : -1)
                                               : local->tm_yday - utc->tm_yday;
    return (int32_t)(days * 86400 + (local->tm_hour - utc->tm_hour) * 3600 + (local->tm_min - utc->tm_min) * 60 +
                     (local->tm_sec - utc->tm_sec));
}

struct logline_time logline_os_now(void) {
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    struct tm local;
    struct tm utc;
    int32_t offset = 0;
    if (localtime_r(&now.tv_sec, &local) != nullptr && gmtime_r(&now.tv_sec, &utc) != nullptr) {
        offset = os_offset(&local, &utc);
    }
    return (struct logline_time){.seconds = (int64_t)now.tv_sec, .nanos = (int32_t)now.tv_nsec, .offset = offset};
}

bool logline_os_env(const char *name, struct buf *out) {
    const char *value = getenv(name);
    if (value == nullptr) {
        return false;
    }
    buf_put(out, str_from(value));
    return true;
}

bool logline_os_cache_dir(struct buf *out) {
    const char *xdg = getenv("XDG_CACHE_HOME");
    if (xdg != nullptr && xdg[0] != '\0') {
        buf_put(out, str_from(xdg));
        return true;
    }
    const char *home = getenv("HOME");
    if (home == nullptr) {
        return false;
    }
    buf_put(out, str_from(home));
    buf_put(out, STR("/.cache"));
    return true;
}

char logline_os_separator(void) {
    return '/';
}

bool logline_os_is_separator(char c) {
    return c == '/';
}

bool logline_os_size(str path, uint64_t *size) {
    struct buf tmp;
    buf_init(&tmp, alloc_heap());
    struct stat st;
    bool ok = stat(os_z(path, &tmp), &st) == 0;
    buf_drop(&tmp);
    if (ok) {
        *size = (uint64_t)st.st_size;
    }
    return ok;
}

bool logline_os_rename(str from, str to) {
    struct buf f, t;
    buf_init(&f, alloc_heap());
    buf_init(&t, alloc_heap());
    bool ok = rename(os_z(from, &f), os_z(to, &t)) == 0;
    buf_drop(&t);
    buf_drop(&f);
    return ok;
}

bool logline_os_make_dirs(str path) {
    struct buf tmp;
    buf_init(&tmp, alloc_heap());
    (void)os_z(path, &tmp);
    bool ok = true;
    for (size_t i = 1; i + 1 < tmp.len && ok; i++) {
        if (tmp.ptr[i] == '/') {
            tmp.ptr[i] = '\0';
            ok = mkdir(tmp.ptr, 0777) == 0 || errno == EEXIST;
            tmp.ptr[i] = '/';
        }
    }
    if (ok) {
        ok = mkdir(tmp.ptr, 0777) == 0 || errno == EEXIST;
    }
    buf_drop(&tmp);
    return ok;
}

static bool os_write(str path, str bytes, int flags) {
    struct buf tmp;
    buf_init(&tmp, alloc_heap());
    int fd = open(os_z(path, &tmp), O_WRONLY | O_CREAT | O_CLOEXEC | flags, 0666);
    buf_drop(&tmp);
    if (fd < 0) {
        return false;
    }
    bool ok = true;
    size_t done = 0;
    while (ok && done < bytes.len) {
        ssize_t wrote = write(fd, &bytes.ptr[done], bytes.len - done);
        if (wrote < 0 && errno == EINTR) {
            continue;
        }
        ok = wrote > 0;
        if (ok) {
            done += (size_t)wrote;
        }
    }
    close(fd);
    return ok;
}

bool logline_os_append(str path, str bytes) {
    return os_write(path, bytes, O_APPEND);
}

bool logline_os_write(str path, str bytes) {
    return os_write(path, bytes, O_TRUNC);
}

bool logline_os_temp_dir(struct buf *out) {
    const char *tmp = getenv("TMPDIR");
    buf_put(out, tmp != nullptr && tmp[0] != '\0' ? str_from(tmp) : STR("/tmp"));
    while (out->len > 1 && out->ptr[out->len - 1] == '/') {
        out->len--;
    }
    return true;
}

bool logline_os_read(str path, struct buf *out) {
    struct buf tmp;
    buf_init(&tmp, alloc_heap());
    int fd = open(os_z(path, &tmp), O_RDONLY | O_CLOEXEC);
    buf_drop(&tmp);
    if (fd < 0) {
        return false;
    }
    char chunk[65536];
    ssize_t got;
    while ((got = read(fd, chunk, sizeof chunk)) > 0 || (got < 0 && errno == EINTR)) {
        if (got > 0) {
            buf_put(out, (str){chunk, (size_t)got});
        }
    }
    close(fd);
    return got == 0;
}

static void os_remove_tree_z(struct buf *path) {
    DIR *d = opendir(path->ptr);
    if (d != nullptr) {
        struct dirent *e;
        size_t len = path->len - 1; // without the zero
        while ((e = readdir(d)) != nullptr) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) {
                continue;
            }
            path->len = len;
            buf_put_byte(path, '/');
            buf_put(path, str_from(e->d_name));
            buf_put_byte(path, '\0');
            struct stat st;
            if (lstat(path->ptr, &st) == 0 && S_ISDIR(st.st_mode)) {
                os_remove_tree_z(path);
            } else {
                unlink(path->ptr);
            }
        }
        closedir(d);
        path->len = len;
        buf_put_byte(path, '\0');
    }
    rmdir(path->ptr);
}

void logline_os_remove_tree(str path) {
    struct buf tmp;
    buf_init(&tmp, alloc_heap());
    (void)os_z(path, &tmp);
    os_remove_tree_z(&tmp);
    buf_drop(&tmp);
}

#endif
