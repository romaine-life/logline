// The log file: a line appended for each event, the file opened and closed for each so log-ship
// sees it at once, moved to <name>.old past LOGLINE_LIMIT.
#include "logline_os.h"

static void logger_init(struct logline_logger *log) {
    buf_init(&log->path, alloc_heap());
    atomic_flag_clear(&log->busy);
}

void logline_open(struct logline_logger *log, str app, str override_var) {
    logger_init(log);
    struct buf name;
    buf_init(&name, alloc_heap());
    buf_put(&name, override_var);
    buf_put_byte(&name, '\0');
    if (override_var.len > 0 && logline_os_env(name.ptr, &log->path) && log->path.len > 0) {
        buf_drop(&name);
        return;
    }
    buf_drop(&name);
    buf_clear(&log->path);
    if (!logline_os_cache_dir(&log->path)) {
        buf_clear(&log->path);
        return;
    }
    char sep = logline_os_separator();
    buf_put_byte(&log->path, sep);
    buf_put(&log->path, app);
    buf_put_byte(&log->path, sep);
    buf_put(&log->path, app);
    buf_put(&log->path, STR(".log"));
}

void logline_open_file(struct logline_logger *log, str path) {
    logger_init(log);
    buf_put(&log->path, path);
}

void logline_close(struct logline_logger *log) {
    buf_drop(&log->path);
}

str logline_path(const struct logline_logger *log) {
    return buf_str(&log->path);
}

struct logline_time logline_now(void) {
    return logline_os_now();
}

void logline_log(struct logline_logger *log, enum logline_level level, str msg, const struct logline_field *fields,
                 size_t count) {
    str path = buf_str(&log->path);
    if (path.len == 0) {
        return;
    }
    struct allocator *a = alloc_heap();
    struct buf line;
    buf_init(&line, a);
    logline_format(&line, logline_os_now(), logline_os_pid(), level, msg, fields, count);
    buf_put_byte(&line, '\n');
    while (atomic_flag_test_and_set_explicit(&log->busy, memory_order_acquire)) {
    }
    uint64_t size;
    if (logline_os_size(path, &size) && size > LOGLINE_LIMIT) {
        struct buf old;
        buf_init(&old, a);
        buf_put(&old, path);
        buf_put(&old, STR(".old"));
        (void)logline_os_rename(path, buf_str(&old));
        buf_drop(&old);
    }
    size_t parent = path.len;
    while (parent > 0 && !logline_os_is_separator(path.ptr[parent - 1])) {
        parent--;
    }
    if (parent > 1) {
        (void)logline_os_make_dirs(str_slice(path, 0, parent - 1));
    }
    (void)logline_os_append(path, buf_str(&line));
    atomic_flag_clear_explicit(&log->busy, memory_order_release);
    buf_drop(&line);
}

void logline_info(struct logline_logger *log, str msg, const struct logline_field *fields, size_t count) {
    logline_log(log, logline_level_info, msg, fields, count);
}

void logline_warn(struct logline_logger *log, str msg, const struct logline_field *fields, size_t count) {
    logline_log(log, logline_level_warn, msg, fields, count);
}

void logline_error(struct logline_logger *log, str msg, const struct logline_field *fields, size_t count) {
    logline_log(log, logline_level_error, msg, fields, count);
}
