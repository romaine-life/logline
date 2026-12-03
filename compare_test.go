package logline

import (
	"encoding/hex"
	"encoding/json"
	"math/rand/v2"
	"os"
	"strings"
	"testing"
	"time"
)

// TestRecordParse writes Parse's answers on generated lines into
// testdata/parse-cases.jsonl when LOGLINE_RECORD is set; rust/tests/compare.rs reads them
// and asks the Rust crate's parse the same, so its errors and the values it reads are
// Go's. Without LOGLINE_RECORD it does nothing.
func TestRecordParse(t *testing.T) {
	if os.Getenv("LOGLINE_RECORD") == "" {
		t.Skip("LOGLINE_RECORD unset")
	}
	f, err := os.Create("testdata/parse-cases.jsonl")
	if err != nil {
		t.Fatal(err)
	}
	defer f.Close()
	enc := json.NewEncoder(f)
	enc.SetEscapeHTML(false)
	type answer struct {
		Line    string     `json:"line"` // hex
		Err     string     `json:"err,omitempty"`
		Time    string     `json:"time,omitempty"`
		PID     int        `json:"pid,omitempty"`
		Level   string     `json:"level,omitempty"`
		Message string     `json:"message,omitempty"` // hex
		Fields  [][]string `json:"fields,omitempty"`  // hex pairs
	}
	record := func(line string) {
		a := answer{Line: hex.EncodeToString([]byte(line))}
		e, err := Parse(line)
		if err != nil {
			a.Err = err.Error()
		} else {
			a.Time = e.Time.Format(TimeLayout)
			a.PID, a.Level = e.PID, string(e.Level)
			a.Message = hex.EncodeToString([]byte(e.Message))
			for _, fl := range e.Fields {
				a.Fields = append(a.Fields, []string{hex.EncodeToString([]byte(fl.Key)), hex.EncodeToString([]byte(fl.Value))})
			}
		}
		if err := enc.Encode(a); err != nil {
			t.Fatal(err)
		}
	}
	bs := "\x5c" // a backslash
	pieces := []string{"a", "b", "z", " ", "=", "\"", bs, "'", "`", "x=1", "k=v",
		string(rune(0xe9)), string(rune(0x65e5)), string(rune(0x1f600)),
		"\x00", "\x01", "\t", "\n", "\r", "\x7f", string(rune(0x85)), string(rune(0xa0)),
		string(rune(0x200b)), string(rune(0x2028)), string(rune(0xfffd)), "\xff", "\xe2\x82"}
	for _, e := range []string{"n", "t", "x41", "x80", "xff", "u00e9", "u2028", "ud800", "U0001f600", "U00110000", "377", "101", "08", "'", "q", "\"", bs, "a", "v", ""} {
		pieces = append(pieces, bs+e)
	}
	word := func(r *rand.Rand, n int) string {
		var b strings.Builder
		for i := 0; i < n; i++ {
			b.WriteString(pieces[r.IntN(len(pieces))])
		}
		return b.String()
	}
	r := rand.New(rand.NewPCG(5, 6))
	stamps := []string{"2026-12-03T12:52:45.518-08:00", "2026-12-03T20:52:45.518Z", "2026-12-03T12:52:45-08:00", "2026-12-03T12:52:45.5180-08:00", "x"}
	levels := []string{"info", "warn", "error", "loud", "INFO", ""}
	for i := 0; i < 6000; i++ {
		var line string
		if r.IntN(2) == 0 {
			// A line Format wrote, perhaps cut or changed.
			var kv []any
			for j, n := 0, r.IntN(4); j < n; j++ {
				kv = append(kv, []string{"k", "a.b", "x_1", "Bad", "é"}[r.IntN(5)], word(r, r.IntN(4)))
			}
			tm := time.Date(2026, 12, 3, 12, 52, 45, 518e6, time.FixedZone("", -8*3600))
			line = Format(tm, 1+r.IntN(99999), []Level{Info, Warn, Error}[r.IntN(3)], word(r, r.IntN(6)), kv...)
			line = strings.TrimSuffix(line, "\n")
			switch r.IntN(4) {
			case 0:
				if len(line) > 0 {
					line = line[:r.IntN(len(line))]
				}
			case 1:
				k := r.IntN(len(line) + 1)
				line = line[:k] + word(r, 1) + line[k:]
			}
		} else {
			// A line put together from parts, quoted values with every escape Go knows and
			// some it doesn't.
			var b strings.Builder
			b.WriteString(stamps[r.IntN(len(stamps))])
			b.WriteString(" pid=" + []string{"7", "0", "-1", "x", "99999999999999999999", ""}[r.IntN(6)])
			b.WriteString(" " + levels[r.IntN(len(levels))])
			if r.IntN(8) != 0 {
				b.WriteString(" ")
				if r.IntN(2) == 0 {
					b.WriteString("\"" + word(r, r.IntN(5)))
					if r.IntN(5) != 0 {
						b.WriteString("\"")
					}
				} else {
					b.WriteString(word(r, r.IntN(4)))
				}
			}
			for j, n := 0, r.IntN(3); j < n; j++ {
				b.WriteString(" " + []string{"k", "a.b", "Bad", ""}[r.IntN(4)] + "=")
				if r.IntN(2) == 0 {
					b.WriteString("\"" + word(r, r.IntN(4)))
					if r.IntN(5) != 0 {
						b.WriteString("\"")
					}
				} else {
					b.WriteString(word(r, r.IntN(3)))
				}
			}
			line = b.String()
		}
		record(line)
	}
}
