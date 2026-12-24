// The log file: a line appended for each event, the file opened and closed for each so log-ship
// sees it at once, moved to <name>.old past LOGLINE_LIMIT; and every file's lines handed on (logline_hand_on).
#include "logline_os.h"

// Who every file's lines are handed to, guarded by hand_busy.
static atomic_flag hand_busy = ATOMIC_FLAG_INIT;
static logline_hand_fn *hand_fn;
static void *hand_ctx;
// This thread is in hand_fn now: what it writes isn't handed on.
static thread_local bool handing;

static void hand_lock(void) {
    while (atomic_flag_test_and_set_explicit(&hand_busy, memory_order_acquire)) {
    }
}

static void hand_unlock(void) {
    atomic_flag_clear_explicit(&hand_busy, memory_order_release);
}

void logline_hand_on(logline_hand_fn *fn, void *ctx) {
    hand_lock();
    hand_fn = fn;
    hand_ctx = ctx;
    hand_unlock();
}

// line, written to path, to whoever is handed the lines.
static void handed(str path, str line) {
    if (handing) {
        return;
    }
    hand_lock();
    logline_hand_fn *fn = hand_fn;
    void *ctx = hand_ctx;
    hand_unlock();
    if (fn != nullptr) {
        handing = true;
        fn(ctx, path, line);
        handing = false;
    }
}

static void logger_init(struct logline_logger *log) {
    buf_init(&log->path, alloc_heap());
    atomic_flag_clear(&log->busy);
}

void logline_logger_open(struct logline_logger *log, str path) {
    logger_init(log);
    buf_put(&log->path, path);
}

void logline_open_kept(struct logline_logger *log, str path) {
    while (atomic_flag_test_and_set_explicit(&log->busy, memory_order_acquire)) {
    }
    if (log->path.len == 0) {
        buf_init(&log->path, alloc_process()); // not the heap of the run that is first, which ends with it
        buf_put(&log->path, path);
    }
    atomic_flag_clear_explicit(&log->busy, memory_order_release);
}

void logline_close(struct logline_logger *log) {
    buf_drop(&log->path);
}

str logline_path(const struct logline_logger *log) {
    return buf_str(&log->path);
}

void logline_status(const struct logline_logger *log, struct buf *out) {
    str path = logline_path(log);
    buf_put(out, path.len > 0 ? path : STR("no log file"));
    if (path.len > 0 && !logline_os_append(path, STR(""))) {
        buf_put(out, STR(" (it can't be written)"));
    }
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
    handed(path, str_slice(buf_str(&line), 0, line.len - 1));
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
