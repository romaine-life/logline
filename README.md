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

**Go** (`forgejo.romaine.life/ix/logline`):

```go
log := logline.Open("home-sync", "HOME_SYNC_LOG") // %LOCALAPPDATA%\home-sync\home-sync.log, or $HOME_SYNC_LOG
log.Warn("download stalled", "step", "tools", "took", took)
defer log.Panic() // a crash is logged, then still ends the program

svc := logline.New(os.Stdout) // a service: its platform ships stdout
```

**C** (`include/logline.h`, a component of the ix world, ORD-129, ORD-149; it replaced the
Rust crate, which is in this repository's history up to `5b07200`). A world component builds it
in through Ammon (`--with logline=<checkout>`, beside ix/base):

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
- **Parsing** gives a `struct logline_entry` whose message and fields are its own `struct buf`s;
  `logline_entry_drop` gives them back, after a failed parse too.
- **`logline_redact(text, out)`** appends the masked text to a `struct buf`. Its patterns are
  PCRE2's, compiled once for the process's life by PCRE2 itself: never dropped, so not through the
  allocator, whose test builds list what is live at exit. Each call's own PCRE2 memory (the match
  data and its heap frames) comes from the allocator, through
  [ix/pcre2-world](https://forgejo.romaine.life/ix/pcre2-world) (kb c-world-memory-model).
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

`Parse` (Go, C#), `parse` (JavaScript) and `logline_parse` (C) read a line back and say
what doesn't fit the standard; log-ship uses Go's to check what it ships. The C answers as
Go's does, in Go's words, but for unusual non-ASCII characters in an error's quoted text, which
Go's `%q` escapes by Unicode's tables and the C by a short list. A quoted value keeps the bytes
its escapes spell, UTF-8 or not, as Go's does; the Rust's `String` made each U+FFFD. The writers
write bytes that aren't UTF-8 as Go does: U+FFFD for each in a message, one for each run in a
value.

## Masking credentials

`Redact` (Go), `redact` (JavaScript), `logline_redact` (C) and `LogLine.Redact` (C#)
replace what looks like a credential with `***`, keeping the rest of the text. Pass any field
or message through it that holds text from outside the program: a command's output or the
arguments it was run with, another tool's error text, a URL, a header, a container's log line.
Text the program writes itself (its own messages, counts, paths it chose) needs none.
In C, a text one of the shapes' searches can't finish on (PCRE2's match limit; Go's RE2 has
none) comes back as `***` whole, since nothing can say it holds no credential.

```go
log.Error("command failed", "name", name, "error", logline.Redact(err.Error()))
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
| `logline.go` | The Go package: `Format`, `Parse`, `Logger` |
| `include/`, `src/`, `test/`, `uses`, `prefix` | The C component, the same API: `src/logline.c` the line, `src/logger.c` the file, `src/redact.c` the masking over PCRE2, `src/os.c` its OS calls; `test/` runs `testdata/golden.json` and `redact.json` and a file log's rotation |
| `dotnet/` | The C# library and its xunit tests (the root `logline.sln` holds both) |
| `js/`, `package.json` | The JavaScript module and its `node --test` tests; the root `package.json` is the npm package |
| `testdata/golden.json` | The cases every implementation writes and reads identically; a new implementation joins by running it |
| `redact.go`, `testdata/redact.json` | `Redact` and the cases every implementation masks identically |

## Testing

```sh
go test ./...
ammon . --name logline --with base=<ix/base checkout>
dotnet test logline.sln
npm test
```

## How it ships

pipeline-templates' `go`, `c`, `dotnet` (Windows), `web-app`
and `release` suites, topic `release-module`: every pull request runs each language's tests,
and a merge that changes the code takes the next tag and publishes it with its source. Each
fleet repository whose `go.mod` requires the module gets a take-up PR, and the release
publishes `@ix/logline` to Forgejo's npm registry, which proposes it to every
repository whose `package.json` uses it. The C is built into ix.exe by the world (kb
c-world-birth-playbook), not taken by tag; C# programs move the
commit or tag they pin. Go fetches the module by its GitHub path (a push mirror of
this repository), which the go suite maps to Forgejo. The repository is public on
both, so a docker build reads it with no credentials.
