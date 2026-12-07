//! The log the world hands a role (kb world-owns-every-log). The handed path is the
//! process's, so this file holds one test.

use std::path::Path;

#[test]
fn a_handed_log_is_where_every_open_writes_and_its_folder_holds_the_rest() {
    let dir = std::env::temp_dir().join(format!("logline-handed-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&dir);
    assert_eq!(logline::handed(), None);
    assert_eq!(logline::beside("x.log"), None);

    let log = dir.join("tuner").join("tuner.log");
    logline::hand(&log);
    logline::hand(dir.join("other.log"));
    assert_eq!(logline::handed(), Some(log.as_path()));

    // Whatever name the role's code opens its log by, the line goes to the handed log.
    let logger = logline::Logger::open("looper", "LOGLINE_HANDED_TEST_UNSET");
    assert_eq!(logger.path(), Some(log.as_path()));
    logger.info("handed", &[]);
    let text = std::fs::read_to_string(&log).unwrap();
    assert!(logline::parse(text.trim_end()).is_ok_and(|e| e.message == "handed"));

    // A test's override still keeps its lines out of the pile.
    let own = dir.join("own.log");
    unsafe { std::env::set_var("LOGLINE_HANDED_TEST_SET", &own) };
    assert_eq!(
        logline::Logger::open("tuner", "LOGLINE_HANDED_TEST_SET").path(),
        Some(own.as_path())
    );

    assert_eq!(
        logline::beside("low.log").as_deref(),
        Some(dir.join("tuner").join("low.log").as_path())
    );
    assert_eq!(
        logline::third_party("llama-server.log").as_deref(),
        Some(Path::new(
            &dir.join("tuner")
                .join("third-party")
                .join("llama-server.log")
        ))
    );
    let _ = std::fs::remove_dir_all(&dir);
}
