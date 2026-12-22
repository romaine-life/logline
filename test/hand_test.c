// Every file's lines handed on (logline_hand_on): each line is handed once, as it was written, with its file; and a line the hand-on writes there itself is written but never handed back to it, so it can't run
// away.
#include "../src/logline_os.h"

#include "check.h"

struct heard {
    struct logline_logger *log; // the hand-on writes a line of its own here, as a sender that logs would
    size_t lines;
    struct buf last, path;
};

static void heard_line(void *ctx, str path, str line) {
    struct heard *h = ctx;
    h->lines++;
    buf_clear(&h->last);
    buf_put(&h->last, line);
    buf_clear(&h->path);
    buf_put(&h->path, path);
    logline_info(h->log, STR("a line made by the hand-on"), nullptr, 0);
}

static size_t lines_in(str path) {
    struct buf text;
    buf_init(&text, alloc_heap());
    (void)logline_os_read(path, &text);
    size_t n = 0;
    for (size_t i = 0; i < text.len; i++) {
        n += text.ptr[i] == '\n';
    }
    buf_drop(&text);
    return n;
}

int main(void) {
    str dir = STR("out/hand_test");
    logline_os_remove_tree(dir);
    struct logline_logger ix, other;
    logline_logger_open(&ix, STR("out/hand_test/ix.log"));
    logline_logger_open(&other, STR("out/hand_test/other.log"));
    struct heard h = {.log = &ix};
    buf_init(&h.last, alloc_heap());
    buf_init(&h.path, alloc_heap());
    logline_hand_on(heard_line, &h);

    logline_warn(&ix, STR("first"), (struct logline_field[]){{STR("step"), STR("one")}}, 1);
    LOGLINE_CHECK(h.lines == 1 && str_eq(buf_str(&h.path), logline_path(&ix)));
    struct logline_entry e = {0};
    struct error err;
    LOGLINE_CHECK(logline_parse(buf_str(&h.last), &e, &err) == status_ok);
    LOGLINE_CHECK(str_eq(buf_str(&e.message), STR("first")) && e.level == logline_level_warn && e.count == 1);
    logline_entry_drop(&e);
    // Its line and the hand-on's own are both in the file; the hand-on's was not handed to it.
    LOGLINE_CHECK(lines_in(STR("out/hand_test/ix.log")) == 2);

    logline_info(&other, STR("elsewhere"), nullptr, 0);
    LOGLINE_CHECK(h.lines == 2 && str_eq(buf_str(&h.path), logline_path(&other)));
    LOGLINE_CHECK(lines_in(STR("out/hand_test/other.log")) == 1);
    logline_info(&ix, STR("second"), nullptr, 0);
    LOGLINE_CHECK(h.lines == 3);
    LOGLINE_CHECK(lines_in(STR("out/hand_test/ix.log")) == 5);

    logline_hand_on(nullptr, nullptr);
    logline_info(&ix, STR("third"), nullptr, 0);
    LOGLINE_CHECK(h.lines == 3);

    buf_drop(&h.path);
    buf_drop(&h.last);
    logline_close(&other);
    logline_close(&ix);
    logline_os_remove_tree(dir);
    return check_end("hand");
}
