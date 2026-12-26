// The home estate's one log line (at-home-tools docs/app-logs.md, AHT-204), written and read as
// the Go package did (in this repository's history); the C, C# and JavaScript run testdata/golden.json:
//
//     2026-11-25T10:30:43.123-08:00 pid=47672 warn download stalled step=tools took=41.2s
//
// The time (RFC 3339, milliseconds, the local zone's offset), the process id, the level (info,
// warn or error), the message, then key=value fields. A message holding '=', starting with a
// quote, or empty is written quoted, so the first word with '=' always starts the fields; a value
// holding a space, quote, '=' or control character is quoted, with Go's escapes.
//
// A struct logline_logger appends lines to a file, opening and closing it for each line so
// log-ship sees every line at once, and moves the file to <name>.old past 1 MiB. logline_parse
// reads a line back. logline_redact masks what looks like a credential.
#ifndef LOGLINE_H
#define LOGLINE_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "base.h"

// How much a line matters.
enum logline_level : uint8_t {
    logline_level_info,
    logline_level_warn,
    logline_level_error,
};

// "info", "warn" or "error".
str logline_level_name(enum logline_level level);
// A level from its name; status_failed with "level \"x\" isn't info, warn or error".
STATUS enum status logline_level_parse(str s, enum logline_level *level, struct error *err);

// The size past which a log file moves to <name>.old and starts again.
#define LOGLINE_LIMIT ((uint64_t)1 << 20)

// A moment with the offset it is written in: the Rust's DateTime<FixedOffset>.
struct logline_time {
    int64_t seconds;    // since 1970-01-01T00:00:00Z
    int32_t nanos;      // 0 to 999,999,999
    int32_t offset;     // the zone's offset east of UTC, in seconds
};

// Now, in the local zone's offset.
struct logline_time logline_now(void);

// One key=value field. A value is text: the caller formats a number or a duration first, as the
// Rust's Display did.
struct logline_field {
    str key;
    str value;
};

// One line, without its newline, appended to out.
void logline_format(struct buf *out, struct logline_time t, uint32_t pid, enum logline_level level, str msg,
                    const struct logline_field *fields, size_t count);

// A parsed line: its message and fields are its own, given back by logline_entry_drop.
struct logline_entry {
    struct logline_time time;
    uint32_t pid;
    enum logline_level level;
    struct buf message;
    struct logline_entry_field {
        struct buf key;
        struct buf value;
    } *fields;
    size_t count;
    size_t cap;
};

// Reads a line written by logline_format (without its newline) into entry, or says in err what
// doesn't fit the standard, in the Go package's words. entry needs logline_entry_drop either way.
STATUS enum status logline_parse(str line, struct logline_entry *entry, struct error *err);
void logline_entry_drop(struct logline_entry *entry);

// A log file. Its calls never fail: a log that can't be written is skipped, since what failed is
// still on the program's screen or exit code. Never log a secret: every home PC's everyday NAS
// sign-in can read the pile. Safe to log to from several threads.
struct logline_logger {
    struct buf path; // empty for none
    atomic_flag busy;
};

// A log at path, which the caller is handed: the world hands every role its log path (kb
// world-owns-every-log), so logline reads no environment and guesses no folder. An empty path
// logs nothing.
void logline_logger_open(struct logline_logger *log, str path);
// An app's one log, open from here to the process's end: the first call opens it, a later one changes nothing. Each run of
// an app is a thread of one process, so several may use the log at once and none of them may close it.
void logline_open_kept(struct logline_logger *log, str path);
// Gives back what the logger holds; never one kept.
void logline_close(struct logline_logger *log);
// The file the logger appends to; empty for none.
str logline_path(const struct logline_logger *log);

// For the person, appended to out: the file the logger appends to and whether it takes lines, or that there is none.
void logline_status(const struct logline_logger *log, struct buf *out);
// Writes one line at level.
void logline_log(struct logline_logger *log, enum logline_level level, str msg, const struct logline_field *fields,
                 size_t count);
void logline_info(struct logline_logger *log, str msg, const struct logline_field *fields, size_t count);
void logline_warn(struct logline_logger *log, str msg, const struct logline_field *fields, size_t count);
void logline_error(struct logline_logger *log, str msg, const struct logline_field *fields, size_t count);

// Who is handed each line a logger writes, with the file it went to: the reader above logline, which logline can't call
// itself (it is under everything, ix/house too). ix/atuin keeps ix.log's lines and the apps' in ix's backend so
// (backend plan 4.2).
typedef void logline_hand_fn(void *ctx, str path, str line);

// From now on every line a logger of this process appends to its file is handed to fn too, once it is written: on the
// writer's thread, with the file's path as logline_logger_open was given it and the line without its newline. One fn
// at a time; nullptr hands none on. A line that is written while fn runs, on fn's thread, is written but not handed
// on, so what fn does can't make more lines for itself (it is never called inside itself).
void logline_hand_on(logline_hand_fn *fn, void *ctx);

// What logline_redact writes in place of a credential.
#define LOGLINE_MARKER "***"

// text with what looks like a credential replaced by LOGLINE_MARKER, the rest kept, appended to
// out. Pass it any field or message holding text from outside the program before logging it: a
// command's output or arguments, another tool's error text, a URL, a header. Every home PC's
// everyday NAS sign-in can read the pile.
void logline_redact(str text, struct buf *out);
// Which bytes of text logline_redact replaces: hidden has one for each, and those are set to 1, the others left as they were.
// For one who reads a text in more than one way, and keeps nothing of what is a credential in any of them.
void logline_redact_places(str text, uint8_t *hidden);
// A line of a log file (without its newline) with its message and every field masked so, appended to out: a field is
// masked with its name before it, so password=x is too, and a line that holds nothing to mask is as it was. False, and
// out left as it was, when it can't be masked: it isn't a line logline writes, or a search can't say whether it holds a
// credential.
bool logline_redact_line(str line, struct buf *out);

#endif
