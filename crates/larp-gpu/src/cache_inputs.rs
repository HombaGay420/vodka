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
    Cow::Borrowed(source)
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
