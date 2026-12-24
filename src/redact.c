// Masking credentials: the estate's one list of credential shapes, the Go package's `secrets`
// exactly as it was (every implementation runs testdata/redact.json). Each keeps the text that names the
// credential and replaces the credential itself.
//
// The patterns are PCRE2's (kb c-world-outside-code: PCRE2 is the world's regex), matched on
// bytes, not UTF-8 characters: classes are spelled out in ASCII, and \b is the ASCII word
// boundary, as the Rust wrote (?-u:\b). A known difference from the Rust's Unicode case folding:
// (?i) here folds ASCII only, so the Kelvin sign is no 'k'.
#include "logline_os.h"

#include <stdatomic.h>

#include <pcre2_world.h>

static const struct {
    const char *pattern;
    const char *with;
} redact_secrets[] = {
    // A private key's text, before the names: to its end line, or all that is left of the text. The last lines of a
    // program can begin inside one, and a log takes them one by one: what stands before an end line, and a full row of one
    // alone (64, 70 or 76 letters of base64, small, big and digits: no hash in hex).
    {"-----BEGIN [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----[\\s\\S]*?"
     "(?:-----END [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----|\\z)",
     LOGLINE_MARKER},
    {"(?<![A-Za-z0-9+/=])(?:[A-Za-z0-9+/]{16,}={0,2}(?:[\\t\\n\\f\\r ]|\\\\[nr])+){0,200}"
     "(?:[A-Za-z0-9+/]+={0,2}(?:[\\t\\n\\f\\r ]|\\\\[nr])*)?-----END [A-Z0-9 ]*PRIVATE KEY(?: BLOCK)?-----",
     LOGLINE_MARKER},
    {"(?<![A-Za-z0-9+/])(?=[A-Za-z0-9+/]{64})(?=[A-Za-z0-9+/]*[A-Z])(?=[A-Za-z0-9+/]*[a-z])"
     "(?=[A-Za-z0-9+/]*[0-9])(?:[A-Za-z0-9+/]{64}|[A-Za-z0-9+/]{70}|[A-Za-z0-9+/]{76})(?![A-Za-z0-9+/=])",
     LOGLINE_MARKER},
    // A URL's query parameter: ?code=, &sig=, &access_token= and the like.
    {"(?i)([?&](?:code|state|sig|signature|token|access_token|id_token|refresh_token|client_secret|password|passwd|"
     "secret|key|api_key|apikey|x-goog-signature|x-amz-signature)=)[^&\\t\\n\\f\\r \"']+",
     "${1}" LOGLINE_MARKER},
    // An Authorization header, with or without its scheme.
    {"(?i)(authorization:[\\t\\n\\f\\r ]*(?:bearer|token|basic)?[\\t\\n\\f\\r ]*)[^\\t\\n\\f\\r '\"]+",
     "${1}" LOGLINE_MARKER},
    {"(?i)(bearer[\\t\\n\\f\\r ]+)[^\\t\\n\\f\\r '\"]+", "${1}" LOGLINE_MARKER},
    {"(?i)\\b(basic[\\t\\n\\f\\r ]+)[a-z0-9._~+/=-]{8,}", "${1}" LOGLINE_MARKER},
    // NAME=value and "name": "value", for the names credentials go by, with anything in front (DB_PASSWORD).
    {"(?i)\\b((?:token|pat|bw_session|[A-Za-z0-9_-]*(?:password|passwd|passphrase|[_-]pass|secret|"
     "(?:api|access|secret|private|account|encryption|signing)[_-]?key))[\"']?"
     "[\\t\\n\\f\\r ]*[=:][\\t\\n\\f\\r ]*[\"']?)[^\\t\\n\\f\\r '\"&]+",
     "${1}" LOGLINE_MARKER},
    // Any name ending in token or _secret, code_verifier and authorization, also in single
    // quotes, keeping an Authorization scheme; a value of digits alone stays.
    {"(?i)\\b((?:[A-Za-z0-9_-]*(?:token|[_-]secret)|code[_-]?verifier|authorization)[\"']?[\\t\\n\\f\\r ]*[=:]"
     "[\\t\\n\\f\\r ]*[\"']?(?:(?:bearer|token|basic)[\\t\\n\\f\\r ]+)?)[^\\t\\n\\f\\r '\"&,;}]*"
     "[^\\t\\n\\f\\r '\"&,;}0-9][^\\t\\n\\f\\r '\"&,;}]*",
     "${1}" LOGLINE_MARKER},
    // A Cookie or Set-Cookie value, every cookie in it, to the end of the line or quote.
    {"(?i)\\b((?:set-)?cookie[\"']?[\\t\\n\\f\\r ]*[=:][\\t\\n\\f\\r ]*[\"']?)[^\\t\\n\\f\\r '\"][^\\n\\r'\"]*",
     "${1}" LOGLINE_MARKER},
    // A command's flag: --token x, --password=x.
    {"(?i)(--(?:token|password|secret|api-key|client-secret)[= ])[^\\t\\n\\f\\r '\"]+", "${1}" LOGLINE_MARKER},
    // The user and password in a URL.
    {"(://)[^/@\\t\\n\\f\\r '\"]+@", "${1}" LOGLINE_MARKER "@"},
    // A JWT: three parts, or two long ones.
    {"eyJ[A-Za-z0-9_-]*\\.[A-Za-z0-9_-]+\\.[A-Za-z0-9_-]+|eyJ[A-Za-z0-9_-]{10,}\\.[A-Za-z0-9_-]{10,}", LOGLINE_MARKER},
    // GitHub tokens, and OpenBao's (hvs., hvb., s., b.).
    {"\\b(?:gh[pousr]_|github_pat_)[A-Za-z0-9_]{20,}", LOGLINE_MARKER},
    {"\\b(?:hvs|hvb|s|b)\\.[A-Za-z0-9_-]{24,}\\b", LOGLINE_MARKER},
    // Anthropic's keys and sign-ins, Google's API keys, and AWS's key ids.
    {"\\b(?:sk-ant-[A-Za-z0-9_-]{16,}|AIza[A-Za-z0-9_-]{35}|(?:AKIA|ASIA)[A-Z0-9]{16}\\b)", LOGLINE_MARKER},
};

// The first two, which only a text with these words is searched for.
#define REDACT_KEY_WORDS "PRIVATE KEY"
enum : size_t { redact_keys = 2 };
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

// in with every match of pattern i replaced, into out (emptied first); the match's memory from
// memory. False when the search can't finish: out is the marker alone.
static bool redact_one(size_t i, pcre2_general_context *memory, str in, struct buf *out) {
    buf_clear(out);
    pcre2_match_data *match = pcre2_match_data_create_from_pattern(redact_compiled[i], memory);
    if (match == nullptr) {
        fault("logline: no memory for a credential pattern's match");
    }
    PCRE2_SIZE size = in.len + in.len / 2 + 64;
    bool finished = true;
    for (;;) {
        buf_reserve(out, size + 1);
        PCRE2_SIZE got = size;
        int rc = pcre2_substitute(redact_compiled[i], (PCRE2_SPTR)(in.len == 0 ? "" : in.ptr), in.len, 0,
                                  PCRE2_SUBSTITUTE_GLOBAL | PCRE2_SUBSTITUTE_OVERFLOW_LENGTH, match, nullptr,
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
    pcre2_match_data_free(match);
    return finished;
}

// logline_redact, saying whether every search finished.
static bool redact_all(str text, struct buf *out) {
    redact_compile();
    struct allocator *a = alloc_heap();
    pcre2_general_context *memory = pcre2_world_context(a);
    struct buf x, y;
    buf_init(&x, a);
    buf_init(&y, a);
    buf_put(&x, text);
    bool finished = true;
    bool key = str_find(text, STR(REDACT_KEY_WORDS)) < text.len;
    for (size_t i = key ? 0 : redact_keys; i < redact_count; i++) {
        finished = redact_one(i, memory, buf_str(&x), &y) && finished;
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
    (void)redact_all(text, out);
}

// The entry's message and values masked in place; *masked: something was.
static bool redact_entry(struct logline_entry *e, bool *masked) {
    struct allocator *a = alloc_heap();
    struct buf text, red;
    buf_init(&text, a);
    buf_init(&red, a);
    bool ok = redact_all(buf_str(&e->message), &red);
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
        ok = redact_all(buf_str(&text), &red) && str_starts_with(buf_str(&red), str_slice(buf_str(&text), 0, name));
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
