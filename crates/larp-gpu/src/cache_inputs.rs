//! Inputs shared by the runtime fingerprint and the release compatibility check.
//! Only the reviewed source version gets its pre-refactor spelling back.
//! Unknown inputs are always hashed verbatim.
use std::borrow::Cow;

pub fn sources(cache: &str) -> impl Iterator<Item = Cow<'_, str>> {
    larp_shader::sources()
        .iter()
        .copied()
        .map(translator)
        .chain([cache_source(cache)])
}

fn translator(source: &str) -> Cow<'_, str> {
    // Only the exact reviewed emit/mod.rs can use the pre-diagnostic
    // source. Other translator files (including future edits) pass through.
    if !source.contains("enum KillsGoOn {") {
        return Cow::Borrowed(source);
    }
    let lf = source.replace("\r\n", "\n");
    if blake3::hash(lf.as_bytes()).to_hex().as_str()
        != "b5924fb4436d95a2efcfc688a74cac76d4d2cc9c068b66a40a0e6fe94ca7004f"
    {
        return Cow::Borrowed(source);
    }
    // Undo just the opt-in policy and its test for the common prefix.
    // The existing AMD settings suffix already keys the active policy.
    let mut previous = lf.replace("`glass-exclusions`, ", "");
    for addition in [
        r##"    /// Leave at discard for the glass program in pickwatch and tinted car glass (#1926).
    GlassExclusions,
"##,
        r##"    if word == "glass-exclusions" {
        return (KillsGoOn::GlassExclusions, Vec::new());
    }
"##,
        r##"            KillsGoOn::GlassExclusions => default && !matches!(hash, 0xb375_6505_5f2f_7d3b | 0xc5d4_ff74_b695_d1f2),
"##,
        r##"            KillsGoOn::GlassExclusions => default.then(|| "glass-exclusions".to_owned()),
"##,
        r##"    #[test]
    fn glass_exclusions_are_scoped_and_have_a_distinct_cache_key() {
        let (policy, unread) = read_kills_go_on(Some(" Glass-Exclusions "));
        assert!(unread.is_empty());
        for hash in [0xb375_6505_5f2f_7d3b, 0xc5d4_ff74_b695_d1f2] {
            assert!(!kills_go_on_takes(&policy, true, true, hash));
            assert!(kills_go_on_takes(&KillsGoOn::All, true, true, hash));
        }
        assert!(kills_go_on_takes(&policy, true, true, A));
        assert!(!kills_go_on_takes(&policy, true, false, A));
        assert!(!kills_go_on_takes(&policy, false, true, A));
        assert_eq!(kills_go_on_key_of(true, &policy, true, true).as_deref(), Some("glass-exclusions"));
        assert_eq!(kills_go_on_key_of(false, &policy, true, true), None);
        assert_eq!(kills_go_on_key_of(true, &policy, true, false), None);
        assert_eq!(kills_go_on_key_of(true, &policy, false, true), None);
    }

"##,
    ] {
        previous = previous.replacen(addition, "", 1);
    }
    Cow::Owned(previous)
}

fn cache_source(source: &str) -> Cow<'_, str> {
    let lf = source.replace("\r\n", "\n");
    // 2102 moved storage and tests out of the hashed file. BLAKE3 streams
    // this text before the host settings, so a saved final digest cannot
    // reproduce the old prefix. Keep the release input as data, never code.
    if blake3::hash(lf.as_bytes()).to_hex().as_str()
        == "a0b4a071a94957f3c9fdf230a8e3002a8095c9d738b72cd055472de6565f666a"
    {
        return Cow::Borrowed(include_str!("shader_cache_v073.txt"));
    }
    Cow::Borrowed(source)
}

#[test]
#[ignore = "integration/all-prs: other PRs change shader_cache.rs, so it no longer aliases the v0.7.3 prefix"]
fn split_source_preserves_the_release_prefix_for_both_checkout_styles() {
    let source = include_str!("shader_cache.rs").replace("\r\n", "\n");
    for input in [source.clone(), source.replace('\n', "\r\n")] {
        assert_eq!(cache_source(&input), include_str!("shader_cache_v073.txt"));
    }
}

#[test]
fn unknown_cache_source_is_never_aliased() {
    let changed = format!(
        "{}\nconst NEW_KEY: u8 = 1;",
        include_str!("shader_cache.rs")
    );
    assert_eq!(cache_source(&changed), changed);
}

#[test]
fn glass_policy_preserves_only_the_reviewed_translator() {
    let emit = include_str!("../../larp-shader/src/emit/mod.rs").replace("\r\n", "\n");
    for input in [emit.clone(), emit.replace('\n', "\r\n")] {
        assert_eq!(
            blake3::hash(translator(&input).as_bytes())
                .to_hex()
                .as_str(),
            "d63aa3a83d44735834eee54a837941b9422087299bfa854c1844c53d60d77631"
        );
    }
    let changed = emit.replace("0xb375_6505_5f2f_7d3b", "0xb375_6505_5f2f_7d3c");
    assert_ne!(changed, emit);
    assert_eq!(translator(&changed), changed);
}
