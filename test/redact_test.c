// testdata/redact.json, which the C# and JavaScript run too: each case masked as it says, and masking
// twice changes nothing. The Rust's tests/redact.rs carried over.
#include "../src/logline_os.h"

#include <stdio.h>

#include <yyjson.h>

#include "check.h"

static str json_str(yyjson_val *v) {
    return (str){yyjson_get_str(v), yyjson_get_len(v)};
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

int main(void) {
    redact_golden();
    return check_end("redact");
}
