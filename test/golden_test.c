// The cases every implementation writes and reads the same way (testdata/golden.json, which the
// Go package runs too), what parse refuses, and a file log appending and rotating: the Rust's
// tests/golden.rs carried over.
#include "../src/logline_os.h"

#include <stdio.h>
#include <string.h>

#include <yyjson.h>

#include "check.h"

static str json_str(yyjson_val *v) {
    return (str){yyjson_get_str(v), yyjson_get_len(v)};
}

static void golden_lines_format_and_parse(void) {
    struct buf file;
    buf_init(&file, alloc_heap());
    LOGLINE_CHECK(logline_os_read(STR("testdata/golden.json"), &file));
    yyjson_doc *doc = yyjson_read(file.ptr, file.len, 0);
    LOGLINE_CHECK(doc != nullptr);
    yyjson_val *cases = yyjson_doc_get_root(doc);
    size_t idx, max;
    yyjson_val *c;
    size_t seen = 0;
    yyjson_arr_foreach(cases, idx, max, c) {
        seen++;
        const char *note = yyjson_get_str(yyjson_obj_get(c, "note"));
        struct logline_time t;
        LOGLINE_CHECK(logline_parse_rfc3339(json_str(yyjson_obj_get(c, "time")), &t));
        enum logline_level level;
        struct error err;
        LOGLINE_CHECK(logline_level_parse(json_str(yyjson_obj_get(c, "level")), &level, &err) == status_ok);
        uint32_t pid = (uint32_t)yyjson_get_uint(yyjson_obj_get(c, "pid"));
        str message = json_str(yyjson_obj_get(c, "message"));
        yyjson_val *in = yyjson_obj_get(c, "message_in");
        str input = in != nullptr ? json_str(in) : message;
        yyjson_val *pairs = yyjson_obj_get(c, "fields");
        size_t count = yyjson_arr_size(pairs);
        struct logline_field fields[16];
        LOGLINE_CHECK(count <= 16);
        for (size_t i = 0; i < count && i < 16; i++) {
            yyjson_val *pair = yyjson_arr_get(pairs, i);
            fields[i] = (struct logline_field){json_str(yyjson_arr_get(pair, 0)), json_str(yyjson_arr_get(pair, 1))};
        }
        str want = json_str(yyjson_obj_get(c, "line"));
        struct buf line;
        buf_init(&line, alloc_heap());
        logline_format(&line, t, pid, level, input, fields, count);
        if (!str_eq(buf_str(&line), want)) {
            fprintf(stderr, "%s:\n  got  %.*s\n  want %.*s\n", note, (int)line.len, line.ptr, (int)want.len, want.ptr);
            LOGLINE_CHECK(false);
        }
        buf_drop(&line);

        struct logline_entry e;
        if (logline_parse(want, &e, &err) != status_ok) {
            fprintf(stderr, "%s: %s\n", note, err.text);
            LOGLINE_CHECK(false);
        } else {
            LOGLINE_CHECK(logline_time_eq(e.time, t) && e.pid == pid && e.level == level);
            LOGLINE_CHECK(str_eq(buf_str(&e.message), message));
            LOGLINE_CHECK(e.count == count);
            for (size_t i = 0; i < e.count && i < count; i++) {
                LOGLINE_CHECK(str_eq(buf_str(&e.fields[i].key), fields[i].key));
                LOGLINE_CHECK(str_eq(buf_str(&e.fields[i].value), fields[i].value));
            }
        }
        logline_entry_drop(&e);
    }
    LOGLINE_CHECK(seen > 0);
    yyjson_doc_free(doc);
    buf_drop(&file);
}

static void parse_refuses_what_isnt_the_standard(void) {
    static const char *lines[] = {
        "",
        "hello",
        "2026-11-25T10:30:43-08:00 pid=1 info no milliseconds",
        "2026-11-25 10:30:43.123 pid=1 info no zone",
        "2026/11/25 10:30:43 strip-owner's old format",
        "2026-11-25T10:30:43.123-08:00 info no pid",
        "2026-11-25T10:30:43.123-08:00 pid=0 info zero pid",
        "2026-11-25T10:30:43.123-08:00 pid=1 debug unknown level",
        "2026-11-25T10:30:43.123-08:00 pid=1 info",
        "2026-11-25T10:30:43.123-08:00 pid=1 info \"unterminated",
        "2026-11-25T10:30:43.123-08:00 pid=1 info msg k=\"unterminated",
        "2026-11-25T10:30:43.123-08:00 pid=1 info msg k=",
        "2026-11-25T10:30:43.123-08:00 pid=1 info \"quoted\"junk",
        "2026-11-25t10:30:43.123-08:00 pid=1 info a lower-case t",  // Go's layout takes only T
        "2026-11-25T23:59:60.123Z pid=1 info a sixtieth second",     // and seconds to 59
    };
    for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) {
        struct logline_entry e;
        struct error err;
        bool accepted = logline_parse(str_from(lines[i]), &e, &err) == status_ok;
        if (accepted) {
            fprintf(stderr, "accepted %s\n", lines[i]);
        }
        LOGLINE_CHECK(!accepted);
        logline_entry_drop(&e);
    }
    // The Go package's words.
    struct logline_entry e;
    struct error err;
    LOGLINE_CHECK(logline_parse(STR("2026-11-25T10:30:43.123-08:00 pid=1 debug x"), &e, &err) == status_failed);
    LOGLINE_CHECK(str_eq(error_text(&err), STR("level \"debug\" isn't info, warn or error")));
    logline_entry_drop(&e);
    LOGLINE_CHECK(logline_parse(STR("2026/11/25 10:30:43 x"), &e, &err) == status_failed);
    LOGLINE_CHECK(str_eq(error_text(&err), STR("time \"2026/11/25\" isn't RFC 3339 with milliseconds and a zone")));
    logline_entry_drop(&e);
}

static void a_file_log_appends_and_rotates(void) {
    struct allocator *a = alloc_heap();
    struct buf dir, path, old, text;
    buf_init(&dir, a);
    buf_init(&path, a);
    buf_init(&old, a);
    buf_init(&text, a);
    char sep = logline_os_separator();
    // Under the folder the tests run in (the builder's working folder): no environment is read.
    buf_format(&dir, "logline-test-%lu", (unsigned long)logline_os_pid());
    buf_put(&path, buf_str(&dir));
    buf_format(&path, "%capp%capp.log", sep, sep);

    struct logline_logger log;
    logline_logger_open(&log, buf_str(&path));
    logline_info(&log, STR("one"), (struct logline_field[]){{STR("n"), STR("1")}}, 1);
    logline_warn(&log, STR("two"), nullptr, 0);
    LOGLINE_CHECK(logline_os_read(buf_str(&path), &text));
    str t = buf_str(&text);
    size_t first = str_find(t, STR("\n"));
    LOGLINE_CHECK(first < t.len);
    str line0 = str_slice(t, 0, first);
    str rest = str_slice(t, first + 1, t.len);
    size_t second = str_find(rest, STR("\n"));
    LOGLINE_CHECK(second + 1 == rest.len); // two lines
    LOGLINE_CHECK(str_ends_with(line0, STR(" info one n=1")));
    struct logline_entry e;
    struct error err;
    LOGLINE_CHECK(logline_parse(line0, &e, &err) == status_ok);
    logline_entry_drop(&e);

    // Past the limit, the file moves to .old and starts again.
    struct buf big;
    buf_init(&big, a);
    for (uint64_t i = 0; i < LOGLINE_LIMIT + 1; i++) {
        buf_put_byte(&big, 'x');
    }
    LOGLINE_CHECK(logline_os_write(buf_str(&path), buf_str(&big)));
    buf_drop(&big);
    logline_error(&log, STR("three"), nullptr, 0);
    buf_put(&old, buf_str(&path));
    buf_put(&old, STR(".old"));
    uint64_t size = 0;
    LOGLINE_CHECK(logline_os_size(buf_str(&old), &size) && size == LOGLINE_LIMIT + 1);
    buf_clear(&text);
    LOGLINE_CHECK(logline_os_read(buf_str(&path), &text));
    LOGLINE_CHECK(str_ends_with(buf_str(&text), STR(" error three\n")));

    logline_close(&log);
    logline_os_remove_tree(buf_str(&dir));
    buf_drop(&text);
    buf_drop(&old);
    buf_drop(&path);
    buf_drop(&dir);
}

// Bytes that aren't UTF-8, as the Go package has them: written as U+FFFD (for each byte in a
// message, for each run of them in a value), and read back from a quoted value's escapes as the
// bytes they spell. An unquoted message loses only the one space before its fields.
static void bytes_that_arent_utf8_and_spaces_as_go_has_them(void) {
    struct buf out;
    buf_init(&out, alloc_heap());
    struct logline_field fields[] = {{STR("k"), (str){"caf\xe9\xff!", 6}}};
    logline_format(&out, (struct logline_time){}, 1, logline_level_info, (str){"a\xff\xfe" "b", 4}, fields, 1);
    LOGLINE_CHECK(str_ends_with(buf_str(&out), STR(" info a\xef\xbf\xbd\xef\xbf\xbd" "b k=caf\xef\xbf\xbd!")));
    buf_drop(&out);

    struct logline_entry e;
    struct error err;
    LOGLINE_CHECK(logline_parse(STR("2026-11-25T10:30:43.123Z pid=1 info x k=\"\\x80\""), &e, &err) == status_ok);
    LOGLINE_CHECK(e.count == 1 && str_eq(buf_str(&e.fields[0].value), (str){"\x80", 1}));
    logline_entry_drop(&e);

    LOGLINE_CHECK(logline_parse(STR("2026-11-25T10:30:43.123Z pid=1 info hello   k=v"), &e, &err) == status_ok);
    LOGLINE_CHECK(str_eq(buf_str(&e.message), STR("hello ")));  // the space before k= goes, the rest stay
    logline_entry_drop(&e);
}

int main(void) {
    golden_lines_format_and_parse();
    parse_refuses_what_isnt_the_standard();
    bytes_that_arent_utf8_and_spaces_as_go_has_them();
    a_file_log_appends_and_rotates();
    return check_end("golden");
}
