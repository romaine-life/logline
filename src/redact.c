// Masking credentials: the estate's one list of credential shapes, the Go package's `secrets`
// exactly as it was (every implementation runs testdata/redact.json). Each keeps the text that names the
// credential and replaces the credential itself.
//
// The patterns are PCRE2's (kb c-world-outside-code: PCRE2 is the world's regex), matched on
// bytes, not UTF-8 characters: classes are spelled out in ASCII, and \b is the ASCII word
// boundary, as the Rust wrote (?-u:\b). A known difference from the Rust's Unicode case folding:
// (?i) here folds ASCII only, so the Kelvin sign is no 'k'.
//
// The time a text takes grows as its length does, whatever its bytes: what may be long is gone through from one place, never
// from each place in it. So a name's pattern begins where its run of letters, digits, '_' and '-' does, if that is as long as
// the pattern's shortest name and '=' or ':' comes after it (REDACT_NAME), and says there what \b said: the '-' before the name's
// first letter, then the rest. What can't be split another way isn't tried again (*+, ?>). And a word that every match has, in
// either case, is said as one of two, the second of which never fits, (?:bearer|#(*F)): of one alone PCRE2 looks for the first
// and last letter's other case to the text's end, again after each it finds. The '#' is before the (*F) so that PCRE2 knows
// what a match begins with. The C# and the JavaScript mask the same with the shorter patterns. (Until 12-26 16 KB of "a-a-a-"
// took 50 s.)
#include "logline_os.h"

#include <stdatomic.h>

#include <base/ascii.h>
#include <pcre2_world.h>

#define REDACT_NAME(least) "(?<![A-Za-z0-9_-])(?=[A-Za-z0-9_-]{" least ",}+[\"']?[\\t\\n\\f\\r ]*+[=:])"

// What a name ends with is looked for at its end alone, backwards: it is all of the run up to there. The '-' or '_' that has to
// stand before some isn't one that the run begins with ("--pass=").
#define REDACT_NOT_ALONE(end) "(?!" end "[\"']?[\\t\\n\\f\\r ]*+[=:])"
#define REDACT_KEY(of) "(?<=" of "key|" of "[_-]key)|"

// After a name's '=' or ':': one without a value takes no such name on the next line for its own, as that one's value would stay.
#define REDACT_NO_VALUE \
    "(?![\\t\\f ]*+[\\n\\r][\\t\\n\\f\\r ]*+[\"']?" \
    "(?:pat|bw_session|(?:set-)?cookie|code[_-]?verifier|authorization|" \
    "[A-Za-z0-9_-]*(?:token|password|passwd|passphrase|[_-]pass|secret|(?:api|access|private|account|encryption|signing)[_-]?key))" \
    "[\"']?[\\t\\n\\f\\r ]*+[=:])"

static const struct {
    const char *pattern;
    const char *with;
    const char *word; // a text without it, in either case, isn't searched
} redact_secrets[] = {
    // A private key's text, before the names: to its end line, or all that is left of the text. The last lines of a
    // program can begin inside one, and a log takes them one by one: what stands before an end line, and a full row of one
    // alone (64, 70 or 76 letters of base64, small, big and digits: no hash in hex).
    {"-----BEGIN [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----[\\s\\S]*?"
     "(?:-----END [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----|\\z)",
     LOGLINE_MARKER, "private key"},
    // Its end line, with the rows before it (redact_rows).
    {"-----END [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----", LOGLINE_MARKER, "private key"},
    {"(?<![A-Za-z0-9+/])(?=[A-Za-z0-9+/]{64})(?=[A-Za-z0-9+/]*[A-Z])(?=[A-Za-z0-9+/]*[a-z])"
     "(?=[A-Za-z0-9+/]*[0-9])(?:[A-Za-z0-9+/]{64}|[A-Za-z0-9+/]{70}|[A-Za-z0-9+/]{76})(?![A-Za-z0-9+/=])",
     LOGLINE_MARKER, nullptr},
    // A URL's query parameter: ?code=, &sig=, &access_token= and the like.
    {"(?i)([?&](?:code|state|sig|signature|token|access_token|id_token|refresh_token|client_secret|password|passwd|"
     "secret|key|api_key|apikey|x-goog-signature|x-amz-signature)=)[^&\\t\\n\\f\\r \"']+",
     "${1}" LOGLINE_MARKER, nullptr},
    // An Authorization header, with or without its scheme.
    {"(?i)((?:authorization|#(*F)):[\\t\\n\\f\\r ]*+(?:(?:bearer|token|basic)[\\t\\n\\f\\r ]*+)?)[^\\t\\n\\f\\r '\"]+",
     "${1}" LOGLINE_MARKER, "authorization:"},
    {"(?i)((?:bearer|#(*F))[\\t\\n\\f\\r ]+)[^\\t\\n\\f\\r '\"]+", "${1}" LOGLINE_MARKER, "bearer"},
    {"(?i)\\b((?:basic|#(*F))[\\t\\n\\f\\r ]+)[a-z0-9._~+/=-]{8,}", "${1}" LOGLINE_MARKER, "basic"},
    // NAME=value and "name": "value", for the names credentials go by, with anything in front (DB_PASSWORD).
    {"(?i)" REDACT_NAME("3") "(-*+" REDACT_NOT_ALONE("pass") "[A-Za-z0-9_-]*+(?:"
     "(?<=\\btoken|\\bpat|\\bbw_session|password|passwd|passphrase|[_-]pass|secret)|"
     "(?<=key)(?:" REDACT_KEY("api") REDACT_KEY("access") REDACT_KEY("secret") REDACT_KEY("private") REDACT_KEY("account")
     REDACT_KEY("encryption") "(?<=signingkey|signing[_-]key)))[\"']?"
     "[\\t\\n\\f\\r ]*[=:]" REDACT_NO_VALUE "[\\t\\n\\f\\r ]*[\"']?)[^\\t\\n\\f\\r '\"&]+",
     "${1}" LOGLINE_MARKER, nullptr},
    // Any name ending in token or _secret, code_verifier and authorization, also in single
    // quotes, keeping an Authorization scheme; a value of digits alone stays.
    {"(?i)" REDACT_NAME("5") "(-*+" REDACT_NOT_ALONE("secret") "[A-Za-z0-9_-]*+"
     "(?<=token|[_-]secret|\\bcodeverifier|\\bcode[_-]verifier|\\bauthorization)[\"']?[\\t\\n\\f\\r ]*[=:]" REDACT_NO_VALUE
     "[\\t\\n\\f\\r ]*[\"']?(?:(?:bearer|token|basic)[\\t\\n\\f\\r ]+)?)[^\\t\\n\\f\\r '\"&,;}]*"
     "[^\\t\\n\\f\\r '\"&,;}0-9][^\\t\\n\\f\\r '\"&,;}]*",
     "${1}" LOGLINE_MARKER, nullptr},
    // A Cookie or Set-Cookie value, every cookie in it, to the end of the line or quote.
    {"(?i)\\b((?:(?:set-)?cookie|#(*F))[\"']?[\\t\\n\\f\\r ]*[=:][\\t\\n\\f\\r ]*[\"']?)[^\\t\\n\\f\\r '\"][^\\n\\r'\"]*",
     "${1}" LOGLINE_MARKER, "cookie"},
    // A command's flag: --token x, --password=x.
    {"(?i)(--(?:token|password|secret|api-key|client-secret)[= ])[^\\t\\n\\f\\r '\"]+", "${1}" LOGLINE_MARKER, nullptr},
    // The user and password in a URL.
    {"(://)[^/@\\t\\n\\f\\r '\"]+@", "${1}" LOGLINE_MARKER "@", nullptr},
    // A JWT: three parts, or two long ones, from the first eyJ of its run.
    {"(?<![A-Za-z0-9_-])((?>[A-Za-z0-9_-]*?(?=eyJ)))"
     "(?:eyJ[A-Za-z0-9_-]*\\.[A-Za-z0-9_-]+\\.[A-Za-z0-9_-]+|eyJ[A-Za-z0-9_-]{10,}\\.[A-Za-z0-9_-]{10,})",
     "${1}" LOGLINE_MARKER, "eyJ"},
    // GitHub tokens, and OpenBao's (hvs., hvb., s., b.).
    {"\\b(?:gh[pousr]_|github_pat_)[A-Za-z0-9_]{20,}", LOGLINE_MARKER, nullptr},
    {"\\b(?:hvs|hvb|s|b)\\.[A-Za-z0-9_-]{24,}\\b", LOGLINE_MARKER, nullptr},
    // Anthropic's keys and sign-ins, Google's API keys, and AWS's key ids.
    {"\\b(?:sk-ant-[A-Za-z0-9_-]{16,}|AIza[A-Za-z0-9_-]{35}|(?:AKIA|ASIA)[A-Z0-9]{16}\\b)", LOGLINE_MARKER, nullptr},
};

enum : size_t { redact_key_end = 1, redact_key_row = 2 };
enum : size_t { redact_count = sizeof redact_secrets / sizeof redact_secrets[0] };

// The patterns, compiled once for the process's life, as the Rust's LazyLock kept them, from ix/base's
// process allocator (a test build lists them at exit as kept, not leaked). Each redaction's own memory
// (its match data and heap frames) comes from the heap. Both go through ix/pcre2-world's context (kb
// c-world-memory-model).
static pcre2_code *redact_compiled[redact_count];
static atomic_int redact_state; // 0 not yet, 1 compiling, 2 ready

static void redact_compile(void) {
    int expected = 0;
    if (atomic_compare_exchange_strong(&redact_state, &expected, 1)) {
        pcre2_general_context *kept = pcre2_world_context(alloc_process());
        pcre2_compile_context *compiling = pcre2_compile_context_create(kept);
        if (compiling == nullptr) {
            fault("logline: no memory to compile the credential patterns");
        }
        for (size_t i = 0; i < redact_count; i++) {
            int code;
            PCRE2_SIZE offset;
            redact_compiled[i] = pcre2_compile((PCRE2_SPTR)redact_secrets[i].pattern, PCRE2_ZERO_TERMINATED, 0, &code,
                                               &offset, compiling);
            if (redact_compiled[i] == nullptr) {
                PCRE2_UCHAR message[256];
                pcre2_get_error_message(code, message, sizeof message);
                fault("logline: credential pattern %zu doesn't compile at %zu: %s", i, (size_t)offset,
                      (const char *)message);
            }
        }
        // The patterns keep the context's functions; the contexts themselves are done with.
        pcre2_compile_context_free(compiling);
        pcre2_general_context_free(kept);
        atomic_store(&redact_state, 2);
        return;
    }
    while (atomic_load(&redact_state) != 2) {
    }
}

static bool redact_base64(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/';
}

// Whether a text has as many letters of base64 in a row as a private key's full row (redact_key_row) at least.
static bool redact_row(str text) {
    size_t run = 0;
    for (size_t i = 0; i < text.len && run < 64; i++) {
        run = redact_base64(text.ptr[i]) ? run + 1U : 0;
    }
    return run >= 64;
}

// Where the base64 rows begin that stand before a private key's end line, which is at end: up to 200 of 16 letters or more,
// and one of any length last, each with its line end, which may be written \n or \r. SIZE_MAX when what stands before it is a
// part of something else. Read backwards, no row is gone through twice.
static size_t redact_rows(str text, size_t end) {
    const char *t = text.ptr;
    size_t from = end == 0 || (t[end - 1] != '=' && !redact_base64(t[end - 1])) ? end : SIZE_MAX;
    size_t at = end;
    for (size_t row = 0; row <= 200; row++) {
        size_t past = at;
        for (;;) {
            if (past > 0 && (t[past - 1] == ' ' || t[past - 1] == '\t' || t[past - 1] == '\n' || t[past - 1] == '\f' ||
                             t[past - 1] == '\r')) {
                past--;
            } else if (past > 1 && (t[past - 1] == 'n' || t[past - 1] == 'r') && t[past - 2] == '\\') {
                from = row == 0 ? past - 1 : from; // the letter alone is a last row too
                past -= 2;
            } else {
                break;
            }
        }
        if (row > 0 && past == at) {
            break;
        }
        size_t letters = past;
        while (letters > 0 && past - letters < 2 && t[letters - 1] == '=') {
            letters--;
        }
        size_t first = letters;
        while (first > 0 && redact_base64(t[first - 1])) {
            first--;
        }
        const size_t least = row == 0 ? 1 : 16;
        const bool written = first > 0 && first < letters && t[first - 1] == '\\' && (t[first] == 'n' || t[first] == 'r');
        if (letters - first >= least && (first == 0 || t[first - 1] != '=')) {
            from = first;
        }
        at = written ? first + 1 : first; // past a line end that is written out
        if (letters - at < least) {
            break;
        }
    }
    return from;
}

// Which bytes of a text its patterns replace, for logline_redact_places. Each pattern goes through what the one before it
// wrote, so where that came from in the text is kept beside it.
struct redact_places {
    uint8_t *hidden;      // of each byte of the text, whether it is replaced
    struct buf from, now; // size_t: of each byte the pattern reads, and of the end, its place in the text; and of what it writes
    size_t told;          // of what it reads, all before it is in now
    size_t tail;          // so many of a match's last bytes are kept, as an address's '@' is
};

static size_t redact_from(const struct redact_places *p, size_t i) {
    return ((const size_t *)(const void *)p->from.ptr)[i];
}

// From one place to another of what the pattern reads is replaced by the marker.
static void redact_hide(struct redact_places *p, size_t from, size_t to) {
    const size_t first = redact_from(p, from), past = redact_from(p, to);
    buf_put(&p->now, str_slice(buf_str(&p->from), p->told * sizeof(size_t), (from - p->told) * sizeof(size_t)));
    for (size_t i = 0; i < STR(LOGLINE_MARKER).len; i++) {
        buf_put(&p->now, (str){(const char *)&first, sizeof first});
    }
    for (size_t i = first; i < past; i++) {
        p->hidden[i] = 1;
    }
    p->told = to;
}

// One replacement that pcre2_substitute made: all of the match after its first group, but the tail.
static int redact_replaced(pcre2_substitute_callout_block *block, void *ctx) {
    struct redact_places *p = ctx;
    if (block->subscount == 1) { // it begins again when what it writes didn't fit
        p->told = 0;
        buf_clear(&p->now);
    }
    redact_hide(p, block->ovector[block->oveccount > 1 ? 3 : 0], block->ovector[1] - p->tail);
    return 0;
}

// The pattern is done: what it wrote is what the next one reads.
static void redact_next(struct redact_places *p) {
    if (p->told > 0) {
        buf_put(&p->now, str_slice(buf_str(&p->from), p->told * sizeof(size_t), SIZE_MAX));
        struct buf swap = p->from;
        p->from = p->now;
        p->now = swap;
    }
    p->told = 0;
    buf_clear(&p->now);
}

// The private keys' last lines (redact_key_end) masked, as redact_one does.
static bool redact_ends(pcre2_match_data *match, str in, struct buf *out, struct redact_places *places) {
    size_t kept = 0, at = 0;
    for (;;) {
        const int rc = pcre2_match(redact_compiled[redact_key_end], (PCRE2_SPTR)in.ptr, in.len, at, 0, match, nullptr);
        if (rc < 0) {
            buf_put(out, str_slice(in, kept, SIZE_MAX));
            return rc == PCRE2_ERROR_NOMATCH;
        }
        const PCRE2_SIZE *found = pcre2_get_ovector_pointer(match);
        const size_t from = redact_rows(in, found[0]);
        at = from == SIZE_MAX ? found[0] + 1 : found[1]; // the next may begin with the dashes that end this one
        if (from != SIZE_MAX) {
            buf_put(out, str_slice(in, kept, from - kept));
            buf_put(out, STR(LOGLINE_MARKER));
            if (places != nullptr) {
                redact_hide(places, from, at);
            }
            kept = at;
        }
    }
}

// in with every match of pattern i replaced, into out (emptied first); the match's memory from
// memory. False when the search can't finish: out is the marker alone.
static bool redact_one(size_t i, pcre2_general_context *memory, str in, struct buf *out, struct redact_places *places) {
    buf_clear(out);
    pcre2_match_data *match = pcre2_match_data_create_from_pattern(redact_compiled[i], memory);
    if (match == nullptr) {
        fault("logline: no memory for a credential pattern's match");
    }
    PCRE2_SIZE size = in.len + in.len / 2 + 64;
    bool finished = true;
    if (i == redact_key_end) {
        finished = redact_ends(match, in, out, places);
        if (!finished) {
            buf_clear(out);
            buf_put(out, STR(LOGLINE_MARKER));
        }
        pcre2_match_data_free(match);
        return finished;
    }
    pcre2_match_context *telling = nullptr;
    if (places != nullptr) {
        telling = pcre2_match_context_create(memory);
        if (telling == nullptr) {
            fault("logline: no memory for a credential pattern's match");
        }
        places->tail = str_from(redact_secrets[i].with).ptr[str_from(redact_secrets[i].with).len - 1U] == '@' ? 1 : 0;
        pcre2_set_substitute_callout(telling, redact_replaced, places);
    }
    for (;;) {
        buf_reserve(out, size + 1);
        PCRE2_SIZE got = size;
        int rc = pcre2_substitute(redact_compiled[i], (PCRE2_SPTR)(in.len == 0 ? "" : in.ptr), in.len, 0,
                                  PCRE2_SUBSTITUTE_GLOBAL | PCRE2_SUBSTITUTE_OVERFLOW_LENGTH, match, telling,
                                  (PCRE2_SPTR)redact_secrets[i].with, PCRE2_ZERO_TERMINATED, (PCRE2_UCHAR *)out->ptr,
                                  &got);
        if (rc >= 0) {
            out->len = got;
            break;
        }
        if (rc != PCRE2_ERROR_NOMEMORY) {
            // A search that can't finish (PCRE2's match, heap or depth limit; Go's RE2 has none)
            // can't say the text holds no credential, so none of it is kept: the marker stands for
            // all of it.
            buf_put(out, STR(LOGLINE_MARKER));
            finished = false;
            break;
        }
        size = got;
    }
    pcre2_match_context_free(telling);
    pcre2_match_data_free(match);
    return finished;
}

// logline_redact, saying whether every search finished; and with places, which bytes it replaced.
static bool redact_all(str text, struct buf *out, struct redact_places *places) {
    redact_compile();
    struct allocator *a = alloc_heap();
    pcre2_general_context *memory = pcre2_world_context(a);
    struct buf x, y;
    buf_init(&x, a);
    buf_init(&y, a);
    buf_put(&x, text);
    bool finished = true;
    for (size_t i = 0; i < redact_count; i++) {
        const char *word = redact_secrets[i].word;
        if ((word != nullptr && !ascii_contains_fold(buf_str(&x), str_from(word))) ||
            (i == redact_key_row && !redact_row(buf_str(&x)))) {
            continue;
        }
        if (!redact_one(i, memory, buf_str(&x), &y, places)) {
            finished = false;
            if (places != nullptr) {
                places->told = 0;
                buf_clear(&places->now);
                redact_hide(places, 0, x.len);
            }
        }
        if (places != nullptr) {
            redact_next(places);
        }
        struct buf swap = x;
        x = y;
        y = swap;
    }
    buf_put(out, buf_str(&x));
    buf_drop(&y);
    buf_drop(&x);
    pcre2_general_context_free(memory);
    return finished;
}

void logline_redact(str text, struct buf *out) {
    (void)redact_all(text, out, nullptr);
}

void logline_redact_places(str text, uint8_t *hidden) {
    struct redact_places p = {.hidden = hidden};
    struct buf out;
    buf_init(&out, alloc_heap());
    buf_init(&p.from, alloc_heap());
    buf_init(&p.now, alloc_heap());
    buf_reserve(&p.from, (text.len + 1U) * sizeof(size_t));
    for (size_t i = 0; i <= text.len; i++) {
        ((size_t *)(void *)p.from.ptr)[i] = i;
    }
    p.from.len = (text.len + 1U) * sizeof(size_t);
    (void)redact_all(text, &out, &p);
    buf_drop(&p.now);
    buf_drop(&p.from);
    buf_drop(&out);
}

// The entry's message and values masked in place; *masked: something was.
static bool redact_entry(struct logline_entry *e, bool *masked) {
    struct allocator *a = alloc_heap();
    struct buf text, red;
    buf_init(&text, a);
    buf_init(&red, a);
    bool ok = redact_all(buf_str(&e->message), &red, nullptr);
    if (ok && !str_eq(buf_str(&red), buf_str(&e->message))) {
        *masked = true;
        buf_clear(&e->message);
        buf_put(&e->message, buf_str(&red));
    }
    for (size_t i = 0; i < e->count && ok; i++) {
        struct logline_entry_field *f = &e->fields[i];
        buf_clear(&text);
        buf_clear(&red);
        buf_put(&text, buf_str(&f->key));
        buf_put_byte(&text, '=');
        size_t name = text.len;
        buf_put(&text, buf_str(&f->value));
        // A name that is itself a credential's shape leaves nothing to write the value under.
        ok = redact_all(buf_str(&text), &red, nullptr) && str_starts_with(buf_str(&red), str_slice(buf_str(&text), 0, name));
        if (ok && !str_eq(buf_str(&red), buf_str(&text))) {
            *masked = true;
            buf_clear(&f->value);
            buf_put(&f->value, str_slice(buf_str(&red), name, red.len - name));
        }
    }
    buf_drop(&red);
    buf_drop(&text);
    return ok;
}

bool logline_redact_line(str line, struct buf *out) {
    struct logline_entry e = {0};
    struct error err;
    bool masked = false;
    bool ok = logline_parse(line, &e, &err) == status_ok && redact_entry(&e, &masked);
    if (ok && !masked) {
        buf_put(out, line);
    } else if (ok) {
        struct allocator *a = alloc_heap();
        struct logline_field *fields = ALLOC(a, struct logline_field, e.count + 1);
        for (size_t i = 0; i < e.count; i++) {
            fields[i] = (struct logline_field){.key = buf_str(&e.fields[i].key), .value = buf_str(&e.fields[i].value)};
        }
        logline_format(out, e.time, e.pid, e.level, buf_str(&e.message), fields, e.count);
        ALLOC_DROP(a, fields, e.count + 1);
    }
    logline_entry_drop(&e);
    return ok;
}
