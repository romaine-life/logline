// testdata/redact.json, which the C# and JavaScript run too: each case masked as it says, and masking
// twice changes nothing. The Rust's tests/redact.rs carried over. And a line already in a log file masked whole
// (logline_redact_line), or refused. And logline_redact_places says the same bytes.
#include "../src/logline_os.h"

#include <stdio.h>

#include <yyjson.h>

#include "check.h"

static str json_str(yyjson_val *v) {
    return (str){yyjson_get_str(v), yyjson_get_len(v)};
}

// What logline_redact_places says is replaced, is: with a marker for each run of it, the text is the masked one (where two
// markers touch, one).
static void places_are(str in, str want) {
    uint8_t *hidden = ALLOC_ZEROED(alloc_heap(), uint8_t, in.len + 1U);
    struct buf got, one;
    buf_init(&got, alloc_heap());
    buf_init(&one, alloc_heap());
    logline_redact_places(in, hidden);
    for (size_t i = 0; i < in.len; i++) {
        if (hidden[i] == 0) {
            buf_put_byte(&got, in.ptr[i]);
        } else if (i == 0 || hidden[i - 1U] == 0) {
            buf_put(&got, STR(LOGLINE_MARKER));
        }
    }
    for (size_t i = 0; i < want.len; i++) {
        const bool again = str_ends_with(buf_str(&one), STR(LOGLINE_MARKER)) && str_starts_with(str_slice(want, i, SIZE_MAX), STR(LOGLINE_MARKER));
        if (again) {
            i += STR(LOGLINE_MARKER).len - 1U;
        } else {
            buf_put_byte(&one, want.ptr[i]);
        }
    }
    LOGLINE_CHECK(str_eq(buf_str(&got), buf_str(&one)));
    buf_drop(&one);
    buf_drop(&got);
    ALLOC_DROP(alloc_heap(), hidden, in.len + 1U);
}

static void redact_golden(void) {
    struct buf file;
    buf_init(&file, alloc_heap());
    LOGLINE_CHECK(logline_os_read(STR("testdata/redact.json"), &file));
    yyjson_doc *doc = yyjson_read(file.ptr, file.len, 0);
    LOGLINE_CHECK(doc != nullptr);
    size_t idx, max, seen = 0;
    yyjson_val *c;
    yyjson_arr_foreach(yyjson_doc_get_root(doc), idx, max, c) {
        seen++;
        const char *note = yyjson_get_str(yyjson_obj_get(c, "note"));
        str in = json_str(yyjson_obj_get(c, "in")), want = json_str(yyjson_obj_get(c, "out"));
        struct buf got, again;
        buf_init(&got, alloc_heap());
        buf_init(&again, alloc_heap());
        logline_redact(in, &got);
        if (!str_eq(buf_str(&got), want)) {
            fprintf(stderr, "%s:\n  got  %.*s\n  want %.*s\n", note, (int)got.len, got.ptr, (int)want.len, want.ptr);
            LOGLINE_CHECK(false);
        }
        places_are(in, want);
        logline_redact(want, &again);
        if (!str_eq(buf_str(&again), want)) {
            fprintf(stderr, "%s: masking twice changed it to %.*s\n", note, (int)again.len, again.ptr);
            LOGLINE_CHECK(false);
        }
        buf_drop(&again);
        buf_drop(&got);
    }
    LOGLINE_CHECK(seen > 0);
    yyjson_doc_free(doc);
    buf_drop(&file);
}

static void line_is(str in, str want) {
    struct buf got;
    buf_init(&got, alloc_heap());
    LOGLINE_CHECK(logline_redact_line(in, &got));
    if (!str_eq(buf_str(&got), want)) {
        fprintf(stderr, "got  %.*s\nwant %.*s\n", (int)got.len, got.ptr, (int)want.len, want.ptr);
        LOGLINE_CHECK(false);
    }
    buf_drop(&got);
}

#define AT "2026-12-15T10:30:43.123-08:00 pid=47672 "

static void redact_lines(void) {
    // Nothing to mask: as it was, byte for byte.
    line_is(STR(AT "info allowed tool=Bash command=\"git status\" took=12ms"),
            STR(AT "info allowed tool=Bash command=\"git status\" took=12ms"));
    // In a quoted value, whose quotes are escaped in the line; and by the field's own name.
    line_is(STR(AT "warn refused command=\"curl -d '{\\\"password\\\": \\\"made-up\\\"}' x\" password=\"made up\" step=2"),
            STR(AT "warn refused command=\"curl -d '{\\\"password\\\": \\\"***\\\"}' x\" password=\"*** up\" step=2"));
    // Not a line of logline's; and one long enough that a search gives up on it: neither is given.
    struct buf got, line;
    buf_init(&got, alloc_heap());
    buf_init(&line, alloc_heap());
    LOGLINE_CHECK(!logline_redact_line(STR("password made-up"), &got));
    buf_put(&line, STR(AT "info "));
    buf_reserve(&line, (size_t)10'100'000);
    for (size_t i = 0; i < (size_t)10'100'000; i++) {
        buf_put_byte(&line, 'a');
    }
    buf_put(&line, STR("=x"));
    LOGLINE_CHECK(!logline_redact_line(buf_str(&line), &got));
    LOGLINE_CHECK(got.len == 0);
    buf_drop(&line);
    buf_drop(&got);
}

// What a program printed may be one long line of anything, and all that is to be sent home waits while it is masked: the time
// grows as the length does, not as its square (16 KB of "a-" took 50 s), and what comes after it is masked still.
static void redact_long(void) {
    static const struct {
        const char *first, *again;
    } lines[] = {{"", "a-"}, {"", "eyJ"}, {"a-b-c-password", " "}, {"authorization:", " "}, {"page_token=", "1"}};
    struct buf line, got;
    buf_init(&line, alloc_heap());
    buf_init(&got, alloc_heap());
    for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++) {
        buf_clear(&line);
        buf_clear(&got);
        buf_put(&line, str_from(lines[i].first));
        while (line.len < (size_t)32 << 10U) {
            buf_put(&line, str_from(lines[i].again));
        }
        const size_t same = line.len;
        buf_put(&line, STR("''\n\"password\": \"made-up\""));
        logline_redact(buf_str(&line), &got);
        LOGLINE_CHECK(str_eq(str_slice(buf_str(&got), 0, same), str_slice(buf_str(&line), 0, same)));
        LOGLINE_CHECK(str_eq(str_slice(buf_str(&got), same, SIZE_MAX), STR("''\n\"password\": \"***\"")));
    }
    buf_drop(&got);
    buf_drop(&line);
}

int main(void) {
    redact_golden();
    redact_long();
    redact_lines();
    return check_end("redact");
}
