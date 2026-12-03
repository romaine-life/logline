//! The crate's `parse` against Go's `Parse`: testdata/parse-cases.jsonl holds Go's answers
//! on 6,000 generated lines (lines `Format` wrote, cut or changed, and lines put together
//! from parts with every escape Go knows and some it doesn't), recorded by the Go package's
//! `TestRecordParse` (`LOGLINE_RECORD=1 go test -run TestRecordParse .`). Each line must be
//! refused in Go's words or read to Go's values. A value Go reads with bytes that aren't
//! UTF-8 (a `\x80` escape) is a Rust `String` here: each such byte is U+FFFD, a known
//! difference counted apart.

use logline::parse;
use serde_json::Value;

fn unhex(s: &str) -> Vec<u8> {
    (0..s.len())
        .step_by(2)
        .map(|i| u8::from_str_radix(&s[i..i + 2], 16).expect("hex"))
        .collect()
}

/// Go's `string([]byte)` as a Rust `String` holds it: a byte that isn't UTF-8 is U+FFFD.
fn text(b: &[u8]) -> String {
    let mut out = String::new();
    for chunk in b.utf8_chunks() {
        out.push_str(chunk.valid());
        for _ in chunk.invalid() {
            out.push(char::REPLACEMENT_CHARACTER);
        }
    }
    out
}

#[test]
fn parse_is_gos() {
    let path = concat!(env!("CARGO_MANIFEST_DIR"), "/../testdata/parse-cases.jsonl");
    let (mut n, mut lossy) = (0, 0);
    let mut bad = Vec::new();
    for l in std::fs::read_to_string(path).unwrap().lines() {
        let c: Value = serde_json::from_str(l).unwrap();
        n += 1;
        let raw = unhex(c["line"].as_str().unwrap());
        // A Go string may hold any bytes; a Rust line is UTF-8, so a line that isn't is
        // read as Rust would get it.
        let line = text(&raw);
        let got = match parse(&line) {
            Err(e) => format!("error: {e}"),
            Ok(e) => {
                let fields: Vec<String> =
                    e.fields.iter().map(|(k, v)| format!("{k}={v:?}")).collect();
                format!(
                    "{} {} {} {:?} [{}]",
                    e.time.format(if e.time.offset().local_minus_utc() == 0 {
                        "%Y-%m-%dT%H:%M:%S%.3fZ"
                    } else {
                        "%Y-%m-%dT%H:%M:%S%.3f%:z"
                    }),
                    e.pid,
                    e.level.as_str(),
                    e.message,
                    fields.join(" ")
                )
            }
        };
        let want = match c["err"].as_str() {
            Some(e) => format!("error: {e}"),
            None => {
                let fields: Vec<String> = c["fields"]
                    .as_array()
                    .map(|a| {
                        a.iter()
                            .map(|f| {
                                let k = text(&unhex(f[0].as_str().unwrap()));
                                let v = text(&unhex(f[1].as_str().unwrap()));
                                format!("{k}={v:?}")
                            })
                            .collect()
                    })
                    .unwrap_or_default();
                format!(
                    "{} {} {} {:?} [{}]",
                    c["time"].as_str().unwrap(),
                    c["pid"].as_i64().unwrap(),
                    c["level"].as_str().unwrap(),
                    text(&unhex(c["message"].as_str().unwrap_or(""))),
                    fields.join(" ")
                )
            }
        };
        let utf8 = std::str::from_utf8(&raw).is_ok()
            && c["message"]
                .as_str()
                .map(|m| std::str::from_utf8(&unhex(m)).is_ok())
                .unwrap_or(true)
            && c["fields"]
                .as_array()
                .map(|a| {
                    a.iter()
                        .all(|f| std::str::from_utf8(&unhex(f[1].as_str().unwrap())).is_ok())
                })
                .unwrap_or(true);
        if got != want {
            if utf8 {
                bad.push(format!("{line:?}\n  go:   {want}\n  rust: {got}"));
            } else {
                lossy += 1;
            }
        }
    }
    assert!(n >= 6000, "only {n} cases");
    assert!(
        bad.is_empty(),
        "{} of {n} differ from Go:\n{}",
        bad.len(),
        bad.iter().take(30).cloned().collect::<Vec<_>>().join("\n")
    );
    eprintln!("{n} lines: Go's answer on all but {lossy}, which hold bytes that aren't UTF-8");
}
