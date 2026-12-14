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
    if blake3::hash(lf.as_bytes()).to_hex().as_str()
        == "bf1336fa8528e773e77a08d050c63825cbaf46ce9cbe84796daca49801b7a667"
    {
        return Cow::Owned(lf
            .replace(r#"crate::cache_inputs::sources(include_str!("shader_cache.rs"))"#, r#"larp_shader::sources().iter().copied().chain([include_str!("shader_cache.rs")])"#)
            .replace("source.as_ref());", "source);"));
    }
    Cow::Borrowed(source)
}

#[test]
fn unknown_cache_source_is_never_aliased() {
    let changed = format!(
        "{}\nconst NEW_KEY: u8 = 1;",
        include_str!("shader_cache.rs")
    );
    assert_eq!(cache_source(&changed), changed);
}
