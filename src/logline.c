// house: counter
// The line: written (logline_format) and read back (logline_parse). parse reads lines other
// programs wrote, so this file is counter code (kb c-world-zones-and-rules).
#include "logline_os.h"

#include <stdckdint.h>
#include <string.h>

// ---- sizes ----

// a + b and a - b on sizes, checked (kb c-world-zones-and-rules): the indexes here stay within
// the text's length, so an overflow is a bug and faults.
static size_t logline_plus(size_t a, size_t b) {
    size_t r;
    if (ckd_add(&r, a, b)) {
        fault("logline: %zu + %zu overflows", a, b);
    }
    return r;
}

static size_t logline_minus(size_t a, size_t b) {
    size_t r;
    if (ckd_sub(&r, a, b)) {
        fault("logline: %zu - %zu is below zero", a, b);
    }
    return r;
}

// ---- UTF-8 ----

// The character at s[i]: its code point in *cp and its length; a byte that starts no valid
// sequence is length 1 with *cp UINT32_MAX.
static size_t logline_decode(str s, size_t i, uint32_t *cp) {
    size_t left = logline_minus(s.len, i);
    unsigned char b[4] = {0};
    for (size_t k = 0; k < 4 && k < left; k++) {
        b[k] = (unsigned char)s.ptr[logline_plus(i, k)];
    }
    *cp = UINT32_MAX;
    if (b[0] < 0x80) {
        *cp = b[0];
        return 1;
    }
    size_t n;
    uint32_t c, min;
    if (b[0] >= 0xc2 && b[0] <= 0xdf) {
        n = 2, c = b[0] & 0x1fu, min = 0x80;
    } else if (b[0] >= 0xe0 && b[0] <= 0xef) {
        n = 3, c = b[0] & 0x0fu, min = 0x800;
    } else if (b[0] >= 0xf0 && b[0] <= 0xf4) {
        n = 4, c = b[0] & 0x07u, min = 0x10000;
    } else {
        return 1;
    }
    if (left < n) {
        return 1;
    }
    for (size_t k = 1; k < n; k++) {
        if ((b[k] & 0xc0U) != 0x80U) {
            return 1;
        }
        c = (c << 6U) | (b[k] & 0x3fU);
    }
    if (c < min || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) {
        return 1;
    }
    *cp = c;
    return n;
}

static void logline_put_utf8(struct buf *out, uint32_t c) {
    if (c < 0x80) {
        buf_put_byte(out, (char)c);
    } else if (c < 0x800) {
        buf_put_byte(out, (char)(0xc0U | (c >> 6U)));
        buf_put_byte(out, (char)(0x80U | (c & 0x3fU)));
    } else if (c < 0x10000) {
        buf_put_byte(out, (char)(0xe0U | (c >> 12U)));
        buf_put_byte(out, (char)(0x80U | ((c >> 6U) & 0x3fU)));
        buf_put_byte(out, (char)(0x80U | (c & 0x3fU)));
    } else {
        buf_put_byte(out, (char)(0xf0U | (c >> 18U)));
        buf_put_byte(out, (char)(0x80U | ((c >> 12U) & 0x3fU)));
        buf_put_byte(out, (char)(0x80U | ((c >> 6U) & 0x3fU)));
        buf_put_byte(out, (char)(0x80U | (c & 0x3fU)));
    }
}

// The Rust's char::is_control: Unicode's Cc, C0, DEL and C1.
static bool logline_is_control(uint32_t c) {
    return c < 0x20 || (c >= 0x7f && c <= 0x9f);
}

// The Rust's char::is_whitespace: Unicode's White_Space.
static bool logline_is_space(uint32_t c) {
    return (c >= 0x09 && c <= 0x0d) || c == 0x20 || c == 0x85 || c == 0xa0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000;
}

// ---- levels ----

str logline_level_name(enum logline_level level) {
    switch (level) {
    case logline_level_info:
        return STR("info");
    case logline_level_warn:
        return STR("warn");
    case logline_level_error:
        return STR("error");
    }
    fault("logline: no level %d", (int)level);
}

// Go's strconv.Quote, for the parse errors' %q: \" \\ and Go's short escapes, other control
// characters and bytes that are no UTF-8 as \xNN, characters Go doesn't print (C1 controls,
// spaces other than ' ', format characters) as \uNNNN.
static bool logline_go_printable(uint32_t c) {
    if (c < 0x80) {
        return c >= 0x20 && c < 0x7f;
    }
    if (logline_is_control(c) || logline_is_space(c)) {
        return false;
    }
    // The format characters (Cf) Go's IsPrint refuses that a log line is likely to hold.
    return !(c == 0xad || (c >= 0x600 && c <= 0x605) || c == 0x61c || c == 0x6dd || c == 0x70f || c == 0x180e ||
             (c >= 0x200b && c <= 0x200f) || (c >= 0x202a && c <= 0x202e) || (c >= 0x2060 && c <= 0x2064) ||
             (c >= 0x2066 && c <= 0x206f) || c == 0xfeff || (c >= 0xfff9 && c <= 0xfffb));
}

static void logline_go_quote(struct buf *out, str s) {
    buf_put_byte(out, '"');
    for (size_t i = 0; i < s.len;) {
        uint32_t c;
        size_t n = logline_decode(s, i, &c);
        if (c == UINT32_MAX) {
            buf_format(out, "\\x%02x", (unsigned)(unsigned char)s.ptr[i]);
        } else if (c == '"' || c == '\\') {
            buf_put_byte(out, '\\');
            buf_put_byte(out, (char)c);
        } else if (logline_go_printable(c)) {
            buf_put(out, str_slice(s, i, n));
        } else {
            switch (c) {
            case '\a':
                buf_put(out, STR("\\a"));
                break;
            case '\b':
                buf_put(out, STR("\\b"));
                break;
            case '\f':
                buf_put(out, STR("\\f"));
                break;
            case '\n':
                buf_put(out, STR("\\n"));
                break;
            case '\r':
                buf_put(out, STR("\\r"));
                break;
            case '\t':
                buf_put(out, STR("\\t"));
                break;
            case '\v':
                buf_put(out, STR("\\v"));
                break;
            default:
                if (c < 0x20 || c == 0x7f) {
                    buf_format(out, "\\x%02x", (unsigned)c);
                } else if (c < 0x10000) {
                    buf_format(out, "\\u%04x", (unsigned)c);
                } else {
                    buf_format(out, "\\U%08x", (unsigned)c);
                }
                break;
            }
        }
        i = logline_plus(i, n);
    }
    buf_put_byte(out, '"');
}

// err's text: before, s as Go's %q writes it, then after.
static void logline_fail_quoted(struct error *err, str before, str s, str after) {
    struct buf b;
    buf_init(&b, alloc_heap());
    buf_put(&b, before);
    logline_go_quote(&b, s);
    buf_put(&b, after);
    error_set(err, "%.*s", (int)b.len, b.ptr);
    buf_drop(&b);
}

STATUS enum status logline_level_parse(str s, enum logline_level *level, struct error *err) {
    if (str_eq(s, STR("info"))) {
        *level = logline_level_info;
    } else if (str_eq(s, STR("warn"))) {
        *level = logline_level_warn;
    } else if (str_eq(s, STR("error"))) {
        *level = logline_level_error;
    } else {
        logline_fail_quoted(err, STR("level "), s, STR(" isn't info, warn or error"));
        return status_failed;
    }
    return status_ok;
}

// ---- time ----

// Days since 1970-01-01 of a civil date (Howard Hinnant's days_from_civil).
static int64_t logline_days_from_civil(int64_t y, int64_t m, int64_t d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void logline_civil_from_days(int64_t z, int64_t *y, int64_t *m, int64_t *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp + (mp < 10 ? 3 : -9);
    *y = yoe + era * 400 + (*m <= 2);
}

// The Rust's to_rfc3339_opts(SecondsFormat::Millis, true): milliseconds, cut not rounded, and Z
// for an offset of zero.
static void logline_put_time(struct buf *out, struct logline_time t) {
    int64_t local = t.seconds + t.offset;
    int64_t days = local >= 0 ? local / 86400 : -((-local + 86399) / 86400);
    int64_t secs = local - days * 86400;
    int64_t y, m, d;
    logline_civil_from_days(days, &y, &m, &d);
    buf_format(out, "%04lld-%02lld-%02lldT%02lld:%02lld:%02lld.%03d", (long long)y, (long long)m, (long long)d,
               (long long)(secs / 3600), (long long)(secs / 60 % 60), (long long)(secs % 60), (int)(t.nanos / 1000000));
    if (t.offset == 0) {
        buf_put_byte(out, 'Z');
    } else {
        int32_t off = t.offset < 0 ? -t.offset : t.offset;
        buf_format(out, "%c%02d:%02d", t.offset < 0 ? '-' : '+', (int)(off / 3600), (int)(off / 60 % 60));
    }
}

static bool logline_digits(str s, size_t at, size_t n, int64_t *v) {
    size_t end = logline_plus(at, n);
    if (end > s.len) {
        return false;
    }
    *v = 0;
    for (size_t i = at; i < end; i++) {
        if (s.ptr[i] < '0' || s.ptr[i] > '9') {
            return false;
        }
        *v = *v * 10 + (s.ptr[i] - '0');
    }
    return true;
}

static bool logline_leap(int64_t y) {
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

bool logline_parse_rfc3339(str s, struct logline_time *t) {
    int64_t y, mo, d, h, mi, se;
    if (!logline_digits(s, 0, 4, &y) || s.len < 19 || s.ptr[4] != '-' || !logline_digits(s, 5, 2, &mo) ||
        s.ptr[7] != '-' || !logline_digits(s, 8, 2, &d) || (s.ptr[10] != 'T' && s.ptr[10] != 't' && s.ptr[10] != ' ') ||
        !logline_digits(s, 11, 2, &h) || s.ptr[13] != ':' || !logline_digits(s, 14, 2, &mi) || s.ptr[16] != ':' ||
        !logline_digits(s, 17, 2, &se)) {
        return false;
    }
    static const int month_days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (mo < 1 || mo > 12 || d < 1 || d > month_days[mo - 1] + (mo == 2 && logline_leap(y)) || h > 23 || mi > 59 ||
        se > 60) {
        return false;
    }
    size_t i = 19;
    int64_t nanos = 0;
    if (i < s.len && s.ptr[i] == '.') {
        i++;
        size_t start = i;
        int64_t scale = 100000000;
        while (i < s.len && s.ptr[i] >= '0' && s.ptr[i] <= '9') {
            nanos += (s.ptr[i] - '0') * scale;
            scale /= 10;
            i++;
        }
        if (i == start) {
            return false;
        }
    }
    int64_t offset;
    if (i < s.len && (s.ptr[i] == 'Z' || s.ptr[i] == 'z')) {
        offset = 0;
        i++;
    } else if (i < s.len && (s.ptr[i] == '+' || s.ptr[i] == '-')) {
        int64_t oh, om;
        size_t colon = logline_plus(i, 3);
        if (!logline_digits(s, logline_plus(i, 1), 2, &oh) || colon >= s.len || s.ptr[colon] != ':' ||
            !logline_digits(s, logline_plus(i, 4), 2, &om) || oh > 23 || om > 59) {
            return false;
        }
        offset = (oh * 3600 + om * 60) * (s.ptr[i] == '-' ? -1 : 1);
        i = logline_plus(i, 6);
    } else {
        return false;
    }
    if (i != s.len) {
        return false;
    }
    // A leap second is the last second again, its nanoseconds past a billion, as chrono keeps it.
    if (se == 60) {
        se = 59;
        nanos += 1000000000;
    }
    int64_t local = logline_days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se;
    *t = (struct logline_time){.seconds = local - offset, .nanos = (int32_t)nanos, .offset = (int32_t)offset};
    return true;
}

bool logline_time_eq(struct logline_time a, struct logline_time b) {
    return a.seconds == b.seconds && a.nanos == b.nanos;
}

// The line's time: exactly three fractional digits and a zone (Z or +hh:mm).
static bool logline_parse_time(str s, struct logline_time *t) {
    // Go's time.Parse(TimeLayout) takes only an upper-case T, and no 60th second.
    if (s.len < 24 || s.ptr[10] != 'T' || s.ptr[17] == '6' || s.ptr[19] != '.') {
        return false;
    }
    for (size_t i = 20; i < 23; i++) {
        if (s.ptr[i] < '0' || s.ptr[i] > '9') {
            return false;
        }
    }
    bool z = s.len == 24 && s.ptr[23] == 'Z';
    bool offset = s.len == 29 && (s.ptr[23] == '+' || s.ptr[23] == '-');
    return (z || offset) && logline_parse_rfc3339(s, t);
}

// ---- writing ----

static bool logline_valid_key(str k) {
    if (k.len == 0 || k.ptr[0] < 'a' || k.ptr[0] > 'z') {
        return false;
    }
    for (size_t i = 1; i < k.len; i++) {
        char c = k.ptr[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-')) {
            return false;
        }
    }
    return true;
}

// The Rust's quote, Go's strconv.Quote for valid UTF-8: \" \\ \n \r \t and the rest of Go's
// short escapes, other control characters as \x.. (C0, DEL) or \u.... (C1).
static void logline_quote(struct buf *out, str s) {
    buf_put_byte(out, '"');
    for (size_t i = 0; i < s.len;) {
        uint32_t c;
        size_t n = logline_decode(s, i, &c);
        switch (c) {
        case '"':
            buf_put(out, STR("\\\""));
            break;
        case '\\':
            buf_put(out, STR("\\\\"));
            break;
        case '\n':
            buf_put(out, STR("\\n"));
            break;
        case '\r':
            buf_put(out, STR("\\r"));
            break;
        case '\t':
            buf_put(out, STR("\\t"));
            break;
        case 0x07:
            buf_put(out, STR("\\a"));
            break;
        case 0x08:
            buf_put(out, STR("\\b"));
            break;
        case 0x0c:
            buf_put(out, STR("\\f"));
            break;
        case 0x0b:
            buf_put(out, STR("\\v"));
            break;
        default:
            if (c < 0x20 || c == 0x7f) {
                buf_format(out, "\\x%02x", (unsigned)c);
            } else if (c != UINT32_MAX && logline_is_control(c)) {
                buf_format(out, "\\u%04x", (unsigned)c);
            } else {
                buf_put(out, str_slice(s, i, n)); // a byte that is no UTF-8 goes as it is
            }
            break;
        }
        i = logline_plus(i, n);
    }
    buf_put_byte(out, '"');
}

static bool logline_has_control(str s) {
    for (size_t i = 0; i < s.len;) {
        uint32_t c;
        i = logline_plus(i, logline_decode(s, i, &c));
        if (c != UINT32_MAX && logline_is_control(c)) {
            return true;
        }
    }
    return false;
}

static bool logline_has_byte(str s, char c) {
    for (size_t i = 0; i < s.len; i++) {
        if (s.ptr[i] == c) {
            return true;
        }
    }
    return false;
}

// v with each run of bytes that start no UTF-8 made one U+FFFD, as Go's strings.ToValidUTF8,
// into out.
static void logline_valid_utf8(str v, struct buf *out) {
    bool in_run = false;
    for (size_t i = 0; i < v.len;) {
        uint32_t c;
        size_t n = logline_decode(v, i, &c);
        if (c == UINT32_MAX) {
            if (!in_run) {
                logline_put_utf8(out, 0xfffdU);
            }
            in_run = true;
        } else {
            buf_put(out, str_slice(v, i, n));
            in_run = false;
        }
        i = logline_plus(i, n);
    }
}

static void logline_put_value(struct buf *out, str raw) {
    struct buf valid;
    buf_init(&valid, alloc_heap());
    logline_valid_utf8(raw, &valid);
    str v = valid.len == 0 ? (str){"", 0} : buf_str(&valid);
    if (v.len == 0 || logline_has_byte(v, ' ') || logline_has_byte(v, '"') || logline_has_byte(v, '=') ||
        logline_has_control(v)) {
        logline_quote(out, v);
    } else {
        buf_put(out, v);
    }
    buf_drop(&valid);
}

// Keeps a message on its line, into out: line breaks become " | ", tabs spaces, other control
// characters go, and white space at either end goes.
static void logline_one_line(str text, struct buf *out) {
    struct allocator *a = alloc_heap();
    // \r\n and \r become \n.
    struct buf unix;
    buf_init(&unix, a);
    for (size_t i = 0; i < text.len; i++) {
        if (text.ptr[i] == '\r') {
            buf_put_byte(&unix, '\n');
            if (logline_plus(i, 1) < text.len && text.ptr[logline_plus(i, 1)] == '\n') {
                i++;
            }
        } else {
            buf_put_byte(&unix, text.ptr[i]);
        }
    }
    // Line breaks at either end go; the rest become " | ". Tabs become spaces, other control
    // characters go.
    str s = buf_str(&unix);
    while (s.len > 0 && s.ptr[0] == '\n') {
        s = str_slice(s, 1, logline_minus(s.len, 1));
    }
    while (s.len > 0 && s.ptr[logline_minus(s.len, 1)] == '\n') {
        s.len--;
    }
    struct buf flat;
    buf_init(&flat, a);
    for (size_t i = 0; i < s.len;) {
        uint32_t c;
        size_t n = logline_decode(s, i, &c);
        if (c == '\n') {
            buf_put(&flat, STR(" | "));
        } else if (c == '\t') {
            buf_put_byte(&flat, ' ');
        } else if (c == UINT32_MAX) {
            logline_put_utf8(&flat, 0xfffdU); // as Go's strings.Map writes a byte that is no UTF-8
        } else if (!logline_is_control(c)) {
            buf_put(&flat, str_slice(s, i, n));
        }
        i = logline_plus(i, n);
    }
    // Unicode white space at either end goes, as the Rust's trim.
    str f = buf_str(&flat);
    size_t start = 0, end = f.len;
    while (start < end) {
        uint32_t c;
        size_t n = logline_decode(f, start, &c);
        if (c == UINT32_MAX || !logline_is_space(c)) {
            break;
        }
        start = logline_plus(start, n);
    }
    while (end > start) {
        size_t back = logline_minus(end, 1);
        while (back > start && ((unsigned char)f.ptr[back] & 0xc0U) == 0x80U) {
            back--;
        }
        uint32_t c;
        size_t n = logline_decode(f, back, &c);
        if (logline_plus(back, n) != end || c == UINT32_MAX || !logline_is_space(c)) {
            break;
        }
        end = back;
    }
    buf_put(out, str_slice(f, start, logline_minus(end, start)));
    buf_drop(&flat);
    buf_drop(&unix);
}

void logline_format(struct buf *out, struct logline_time t, uint32_t pid, enum logline_level level, str msg,
                    const struct logline_field *fields, size_t count) {
    logline_put_time(out, t);
    str name = logline_level_name(level);
    buf_format(out, " pid=%lu %.*s ", (unsigned long)pid, (int)name.len, name.ptr);
    struct buf m;
    buf_init(&m, alloc_heap());
    logline_one_line(msg, &m);
    str one = buf_str(&m);
    if (one.len == 0 || logline_has_byte(one, '=') || one.ptr[0] == '"') {
        logline_quote(out, one);
    } else {
        buf_put(out, one);
    }
    buf_drop(&m);
    for (size_t i = 0; i < count; i++) {
        str key = logline_valid_key(fields[i].key) ? fields[i].key : STR("bad_key");
        buf_put_byte(out, ' ');
        buf_put(out, key);
        buf_put_byte(out, '=');
        logline_put_value(out, fields[i].value);
    }
}

// ---- reading ----

static int logline_hex(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

// Go's strconv.QuotedPrefix and Unquote of it: the double-quoted string at the start of s, its
// value into out and its length (quotes included) into *len. A value with bytes that aren't
// UTF-8 (an escape of byte 0x80, say) holds U+FFFD for each, as the Rust's String did.
static bool logline_unquote_prefix(str s, struct buf *out, size_t *len) {
    if (s.len == 0 || s.ptr[0] != '"') {
        return false;
    }
    struct buf raw;
    buf_init(&raw, alloc_heap());
    bool ok = false;
    size_t i = 1;
    while (i < s.len) {
        char c = s.ptr[i];
        if (c == '"') {
            ok = true;
            i++;
            break;
        }
        if (c == '\n') {
            break;
        }
        if (c != '\\') {
            buf_put_byte(&raw, c);
            i++;
            continue;
        }
        if (logline_plus(i, 1) >= s.len) {
            break;
        }
        char e = s.ptr[logline_plus(i, 1)];
        i = logline_plus(i, 2);
        int simple = e == 'a'    ? '\a'
                     : e == 'b'  ? '\b'
                     : e == 'f'  ? '\f'
                     : e == 'n'  ? '\n'
                     : e == 'r'  ? '\r'
                     : e == 't'  ? '\t'
                     : e == 'v'  ? '\v'
                     : e == '\\' ? '\\'
                     : e == '"'  ? '"'
                                 : -1;
        if (simple >= 0) {
            buf_put_byte(&raw, (char)simple);
            continue;
        }
        size_t digits = e == 'x' ? 2 : e == 'u' ? 4 : e == 'U' ? 8 : 0;
        if (digits > 0) {
            if (logline_plus(i, digits) > s.len) {
                goto done;
            }
            uint32_t v = 0;
            for (size_t k = 0; k < digits; k++) {
                int h = logline_hex(s.ptr[logline_plus(i, k)]);
                if (h < 0) {
                    goto done;
                }
                v = v * 16 + (uint32_t)h;
            }
            i = logline_plus(i, digits);
            if (e == 'x') {
                buf_put_byte(&raw, (char)v);
            } else {
                if (v > 0x10ffff || (v >= 0xd800 && v <= 0xdfff)) {
                    goto done;
                }
                logline_put_utf8(&raw, v);
            }
            continue;
        }
        if (e >= '0' && e <= '7') {
            if (logline_plus(i, 2) > s.len) {
                goto done;
            }
            uint32_t v = (uint32_t)(e - '0');
            for (size_t k = 0; k < 2; k++) {
                char o = s.ptr[logline_plus(i, k)];
                if (o < '0' || o > '7') {
                    goto done;
                }
                v = v * 8 + (uint32_t)(o - '0');
            }
            i = logline_plus(i, 2);
            if (v > 255) {
                goto done;
            }
            buf_put_byte(&raw, (char)v);
            continue;
        }
        goto done; // \' and anything else
    }
done:
    if (ok) {
        // What the escapes spell, a \x80 that is no UTF-8 included, as Go's strconv.Unquote.
        if (raw.len > 0) {
            buf_put(out, buf_str(&raw));
        }
        *len = i;
    }
    buf_drop(&raw);
    return ok;
}

// Where the first " key=" starts in an unquoted message's line, or s.len.
static size_t logline_first_field(str s) {
    for (size_t i = 0; i < s.len; i++) {
        if (s.ptr[i] != ' ') {
            continue;
        }
        str rest = str_slice(s, logline_plus(i, 1), s.len);
        str word = str_slice(rest, 0, str_find(rest, STR(" ")));
        size_t eq = str_find(word, STR("="));
        if (eq < word.len && logline_valid_key(str_slice(word, 0, eq))) {
            return i;
        }
    }
    return s.len;
}

// s split at its first sep: before into *head, after into *tail; false when there is none.
static bool logline_split(str s, char sep, str *head, str *tail) {
    for (size_t i = 0; i < s.len; i++) {
        if (s.ptr[i] == sep) {
            *head = str_slice(s, 0, i);
            *tail = str_slice(s, logline_plus(i, 1), s.len);
            return true;
        }
    }
    return false;
}

// u32::from_str: an optional '+' and one or more digits, within 32 bits.
static bool logline_parse_u32(str s, uint32_t *v) {
    if (s.len > 0 && s.ptr[0] == '+') {
        s = str_slice(s, 1, s.len);
    }
    if (s.len == 0) {
        return false;
    }
    uint64_t n = 0;
    for (size_t i = 0; i < s.len; i++) {
        if (s.ptr[i] < '0' || s.ptr[i] > '9') {
            return false;
        }
        n = n * 10 + (uint64_t)(s.ptr[i] - '0');
        if (n > UINT32_MAX) {
            return false;
        }
    }
    *v = (uint32_t)n;
    return true;
}

static void logline_entry_push(struct logline_entry *e, str key, const struct buf *value) {
    struct allocator *a = alloc_heap();
    if (e->count == e->cap) {
        size_t cap = 4;
        if (e->cap != 0 && ckd_mul(&cap, e->cap, 2)) {
            fault("logline: %zu fields overflow", e->cap);
        }
        e->fields = e->fields == nullptr ? ALLOC(a, struct logline_entry_field, cap)
                                         : ALLOC_RESIZE(a, e->fields, e->cap, cap);
        e->cap = cap;
    }
    struct logline_entry_field *f = &e->fields[e->count++];
    buf_init(&f->key, a);
    buf_init(&f->value, a);
    buf_put(&f->key, key);
    buf_put(&f->value, buf_str(value));
}

void logline_entry_drop(struct logline_entry *entry) {
    for (size_t i = 0; i < entry->count; i++) {
        buf_drop(&entry->fields[i].key);
        buf_drop(&entry->fields[i].value);
    }
    ALLOC_DROP(alloc_heap(), entry->fields, entry->cap);
    entry->fields = nullptr;
    entry->count = entry->cap = 0;
    buf_drop(&entry->message);
}

STATUS enum status logline_parse(str line, struct logline_entry *entry, struct error *err) {
    struct allocator *a = alloc_heap();
    *entry = (struct logline_entry){};
    buf_init(&entry->message, a);
    str stamp, rest;
    if (!logline_split(line, ' ', &stamp, &rest)) {
        error_set(err, "no time");
        return status_failed;
    }
    if (!logline_parse_time(stamp, &entry->time)) {
        logline_fail_quoted(err, STR("time "), stamp, STR(" isn't RFC 3339 with milliseconds and a zone"));
        return status_failed;
    }
    str pid;
    if (!logline_split(rest, ' ', &pid, &rest) || !str_starts_with(pid, STR("pid=")) ||
        !logline_parse_u32(str_slice(pid, 4, pid.len), &entry->pid) || entry->pid == 0) {
        error_set(err, "no pid=<n> after the time");
        return status_failed;
    }
    str level, after;
    bool has_rest = logline_split(rest, ' ', &level, &after);
    if (!has_rest) {
        level = rest;
    }
    if (logline_level_parse(level, &entry->level, err) != status_ok) {
        return status_failed;
    }
    if (!has_rest) {
        error_set(err, "no message");
        return status_failed;
    }
    rest = after;
    if (rest.len > 0 && rest.ptr[0] == '"') {
        size_t used;
        if (!logline_unquote_prefix(rest, &entry->message, &used)) {
            error_set(err, "unterminated quoted message");
            return status_failed;
        }
        rest = str_slice(rest, used, rest.len);
    } else {
        size_t end = logline_first_field(rest);
        str message = str_slice(rest, 0, end);
        // One space, the one before the fields, as Go's strings.TrimSuffix.
        if (message.len > 0 && message.ptr[logline_minus(message.len, 1)] == ' ') {
            message.len--;
        }
        buf_put(&entry->message, message);
        rest = str_slice(rest, end, rest.len);
    }
    struct buf value;
    buf_init(&value, a);
    enum status got = status_ok;
    while (rest.len > 0) {
        if (rest.ptr[0] != ' ') {
            logline_fail_quoted(err, STR("junk after the message: "), rest, STR(""));
            got = status_failed;
            break;
        }
        rest = str_slice(rest, 1, rest.len);
        str key, val;
        if (!logline_split(rest, '=', &key, &val) || !logline_valid_key(key)) {
            logline_fail_quoted(err, STR("field "), rest, STR(" isn't key=value"));
            got = status_failed;
            break;
        }
        buf_clear(&value);
        if (val.len > 0 && val.ptr[0] == '"') {
            size_t used;
            if (!logline_unquote_prefix(val, &value, &used)) {
                error_set(err, "field %.*s: unterminated quote", (int)key.len, key.ptr);
                got = status_failed;
                break;
            }
            rest = str_slice(val, used, val.len);
        } else {
            // Go's strings.Cut at the space: a single space ending the line ends it.
            str v, r;
            if (!logline_split(val, ' ', &v, &r)) {
                v = val;
                r = (str){};
            }
            if (v.len == 0) {
                error_set(err, "field %.*s has no value", (int)key.len, key.ptr);
                got = status_failed;
                break;
            }
            buf_put(&value, v);
            rest = r.len == 0 ? (str){} : str_slice(val, v.len, val.len);
        }
        logline_entry_push(entry, key, &value);
    }
    buf_drop(&value);
    return got;
}
