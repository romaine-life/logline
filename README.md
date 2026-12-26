# logline

> A library of [ordos](https://forgejo.romaine.life/ix/ix): ordos is its first consumer,
> and what ordos needs decides a change here. Repositories outside ordos use it too, from
> `forgejo.romaine.life/ix/logline`; what they need comes second.

The home estate's one log line, and the libraries every program writes it with
([AHT-204](https://openproject.home.romaine.life/wp/AHT-204)):

```text
2026-11-25T10:30:43.123-08:00 pid=47672 warn download stalled step=tools took=41.2s
```

The time (RFC 3339, milliseconds, the local zone's offset), the process id, the level
(`info`, `warn` or `error`), the message, then `key=value` fields. A message holding `=`,
starting with a quote, or empty is written quoted, so the first word with `=` always starts
the fields; a value holding a space, quote, `=` or control character is quoted, with Go's
escapes. A message's line breaks become ` | `. One line per event, the file opened and
closed for each line (so log-ship sees it at once), moved to `<name>.old` past 1 MiB.
Never log a secret: every home PC's everyday NAS sign-in can read the pile.

log-ship's [docs/app-logs.md](https://forgejo.romaine.life/romaine-life/log-ship/src/branch/main/docs/app-logs.md)
is where the standard is written down, with how logs are shipped and searched; this
repository is how a program follows it.

## Using it

**C** (`include/logline.h`, a component of the ix world, ORD-129, ORD-149; it replaced the
Rust crate, which is in this repository's history up to `5b07200`). A world component builds it
in through ix/builder, beside ix/base:

```c
#include "logline.h"

struct logline_logger log;
logline_logger_open(&log, log_path); // the path the world handed the role
logline_warn(&log, STR("download stalled"),
             (struct logline_field[]){{STR("step"), STR("tools")}, {STR("took"), took_text}}, 2);
logline_close(&log);
```

What a later port relies on:

- **Its prefix is `logline_`** (`LOGLINE_` for macros), in the `prefix` file the house checker
  reads. Strings are base's `str`; owned text is base's `struct buf`; failures are `STATUS enum
  status` with base's `struct error`.
- **A field's value is text:** the Rust took `&dyn Display`; a C caller formats a number or a
  duration into a `str` first, as the Rust's `Display` would have written it.
- **Levels** are `logline_level_info`, `logline_level_warn` and `logline_level_error`;
  `logline_info`, `logline_warn` and `logline_error` are the calls.
- **A logger owns its path** (`logline_logger_open`) and gives it back with
  `logline_close`, so a test that opens one closes it before it exits (the allocator's leak
  check). It is safe from several threads: a spin lock guards rotate-and-append until ix/platform
  has a mutex in C (ORD-166's register).
- **The world hands a role its log path** (kb world-owns-every-log): a role calls
  `logline_logger_open` with it. logline reads no environment and guesses no folder (kb
  c-world-strangers-enforced: only ix/platform reads the environment); the Rust's override
  variable and %LOCALAPPDATA% lookup are gone.
- **Every file's lines are handed on** (`logline_hand_on(fn, ctx)`): each line a logger of the process writes goes to
  `fn` too, with its file's path, once it is written, on the writer's thread. logline is under everything and calls nothing above it, so the
  reader is the one above: ix/atuin keeps ix.log's lines and the apps' in ix's backend this way (backend plan 4.2). A line written
  while `fn` runs, on its thread, is written but not handed on, so `fn` can't feed itself; `test/hand_test.c` shows it.
- **A line already written is masked by `logline_redact_line(line, out)`**: its message and each field, with the field's
  name before its value, so `password=x` is masked too. It says false, and gives nothing, for a line it can't mask: one
  logline doesn't write, or one a shape's search can't finish on.
- **Parsing** gives a `struct logline_entry` whose message and fields are its own `struct buf`s;
  `logline_entry_drop` gives them back, after a failed parse too.
- **`logline_redact(text, out)`** appends the masked text to a `struct buf`. Its patterns are
  PCRE2's, compiled once for the process's life from ix/base's process allocator (a test build
  lists them at exit as kept, not leaked); each call's own PCRE2 memory (the match data and its heap
  frames) comes from the heap. Both go through
  [ix/pcre2-world](https://forgejo.romaine.life/ix/pcre2-world) (kb c-world-memory-model).
  `logline_redact_places(text, hidden)` says which bytes that replaces, for one who reads a text in more than one way.
- **Outside code** (`uses`): PCRE2, and yyjson for the tests, by their names on the world's list
  (ix/ix `release/outside.pin`), which pins and configures them for every component.
- **Its OS calls are in one file, `src/os.c`,** marked `// house: os` (Nelson, 2026-12-08: an
  exception to kb c-world-platforms): the process id, the clock and the local offset, the
  environment, and the file's size, move, folder and append. Paths are UTF-8, UTF-16 to Windows.
  `src/logline.c`, the line's reader, is marked `// house: counter`.

**C#** (`dotnet/Logline`, namespace `RomaineLife.Logline`; .NET 9, no packages). The estate
has no NuGet feed, so a program builds the source in: its project compiles
`dotnet/Logline/*.cs` from a copy of this repository pinned at a release tag
(`<Compile Include="...\dotnet\Logline\*.cs" />`), or references `dotnet/Logline/Logline.csproj`.
Compiling it in keeps a mod such as spirelens one assembly, as its hot-reloaded Core is.

```csharp
var log = Logger.Open("spirelens", "SPIRELENS_LOG");
log.Warn("download stalled", ("step", "tools"), ("took", took));
log.Error("ingest failed", ("error", LogLine.Redact(e.Message)));

var svc = new Logger(Console.Out); // a service: its platform ships stdout
```

**JavaScript** (`@ix/logline`, `js/logline.mjs`; an ES module for Node 20 and later,
no dependencies). Each release publishes it to Forgejo's npm registry at the release's
version (pipeline-templates' `packages.mjs`); a service takes it with the registry lines in
an `.npmrc` beside its `package.json` and an exact pin, and every later release proposes
itself to that service as a take-up PR:

```text
@ix:registry=https://forgejo.romaine.life/api/packages/ix/npm/
//forgejo.romaine.life/api/packages/ix/npm/:_authToken=${FORGEJO_PACKAGES_TOKEN}
```

```js
import {Logger, redact} from '@ix/logline';

const log = Logger.stream(process.stdout); // a service: its platform ships stdout
log.warn('download stalled', {step: 'tools', took: '41.2s'});
log.error('upstream failed', {error: redact(err.message)});

const file = Logger.open('pokosmari', 'POKOSMARI_LOG'); // a file, as a program on a PC writes
```

Fields are an object or an array of `[key, value]` pairs; a value is written with `String()`.

`LogLine.Parse` (C#), `parse` (JavaScript) and `logline_parse` (C) read a line back and say
what doesn't fit the standard. The C answers as the Go package did (in this repository's
history), in its words; an error's quoted text is ix/gotext's `gotext_quote`. A quoted value keeps the bytes
its escapes spell, UTF-8 or not, as Go's did; the Rust's `String` made each U+FFFD. The writers
write bytes that aren't UTF-8 as Go did: U+FFFD for each in a message, one for each run in a
value.

## Masking credentials

`redact` (JavaScript), `logline_redact` (C) and `LogLine.Redact` (C#)
replace what looks like a credential with `***`, keeping the rest of the text. Pass any field
or message through it that holds text from outside the program: a command's output or the
arguments it was run with, another tool's error text, a URL, a header, a container's log line.
Text the program writes itself (its own messages, counts, paths it chose) needs none.
In C, a text one of the shapes' searches can't finish on (PCRE2's match limit; Go's RE2 has
none) comes back as `***` whole, since nothing can say it holds no credential.
In C the time a text takes grows as its length does, whatever its bytes (`src/redact.c` says how its patterns see to that):
1 MB took 0.1 to 0.7 s of ordinary text and at most 1.2 s of 1,600 made to be slow, on upstairspc at work, 2026-12-26.
Until that day 16 KB of `a-a-a-` took 50 s; the C# and the JavaScript still have those patterns.

```c
logline_redact(error_text, &masked); // appended to a struct buf
```

It holds the estate's one list of credential shapes; a program never keeps its own:

| Shape | Example, masked |
| --- | --- |
| A URL's credential parameter (`code`, `state`, `sig`, `token`, `access_token`, `password`, `key`, cloud signatures...) | `/callback?code=***&state=***` |
| An `Authorization` header, a bearer token, basic credentials | `Authorization: Bearer ***` |
| A name credentials go by, as `NAME=value` or a JSON field (`token`, `password`, `secret`, `api_key`, `client_secret`, `pat`, `BW_SESSION`...) | `PASSWORD=***`, `"password": "***"` |
| Any name ending in `token` or `_secret` (`refresh_token`, `id_token`, `session_token`, `accessToken`, `X-Auth-Token`...), `code_verifier` and `authorization`, as `NAME=value`, `name: value`, a JSON or single-quoted field, or a URL parameter; a value of digits alone (`"page_token": 2`) is kept, and so are `tokens=3`, `max_tokens`, `token_type` | `refresh_token=***`, `"id_token": "***"` |
| A `Cookie` or `Set-Cookie` value, every cookie in it, to the end of the line or quote | `Cookie: ***` |
| A flag (`--token`, `--password`, `--secret`, `--api-key`, `--client-secret`) | `--client-secret ***` |
| The user and password in a URL | `https://***@forgejo.romaine.life/x` |
| A JWT, a GitHub token, an OpenBao token | `***` |

A new shape goes into every implementation and `testdata/redact.json`, which they all run.

## How it fits together

| Path | Holds |
| --- | --- |
| `include/`, `src/`, `test/`, `uses`, `prefix` | The C component, the same API: `src/logline.c` the line, `src/logger.c` the file, `src/redact.c` the masking over PCRE2, `src/os.c` its OS calls; `test/` runs `testdata/golden.json` and `redact.json` and a file log's rotation |
| `dotnet/` | The C# library and its xunit tests (the root `logline.sln` holds both) |
| `js/`, `package.json` | The JavaScript module and its `node --test` tests; the root `package.json` is the npm package |
| `testdata/golden.json` | The cases every implementation writes and reads identically; a new implementation joins by running it |
| `testdata/redact.json` | The cases every implementation masks identically |

## Testing

```sh
bootstrap test ix/logline=<this checkout>   # in an ix/ix checkout (its ix.md, §8.1)
dotnet test logline.sln
npm test
```

## How it ships

pipeline-templates' `c`, `dotnet` (Windows), `web-app`
and `release` suites, topic `release-module`: every pull request runs each language's tests,
and a merge that changes the code takes the next tag and publishes it with its source. The release
publishes `@ix/logline` to Forgejo's npm registry, which proposes it to every
repository whose `package.json` uses it. The C is built into ix.exe by the world (kb
c-world-birth-playbook), not taken by tag; C# programs move the
commit or tag they pin.

The Go package `logline` went (SES-1020): the only program importing it, romaine-life/strip, is
archived. Its last state is the commit before the one that removed it; its tags stay where they are.
