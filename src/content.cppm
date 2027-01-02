// luban.xfs.content: what bytes are called.
export module luban.xfs.content;

import std;
import luban.sha.sha256;

export namespace luban::xfs {

// What bytes are called: the algorithm, then its digest (`sha256:` and 64 hexadecimal digits). Equal
// bytes have equal names and are stored once; the algorithm is part of the name so that another can be
// used beside it later.
class ContentId {
public:
    ContentId() = default;                                           // names nothing
    static ContentId of(std::span<const std::byte> bytes);
    static ContentId of(std::string_view bytes);
    static std::optional<ContentId> parse(std::string_view text);    // nothing when it is not one

    static ContentId from(const std::array<std::uint32_t, 8>& digest);    // of a SHA-256 digest
    const std::string& text() const { return text_; }
    bool empty() const { return text_.empty(); }
    auto operator<=>(const ContentId&) const = default;

private:
    std::string text_;
};

// The same name, for bytes that arrive a piece at a time: a file of any length is named without ever
// being held whole.
class ContentHash {
public:
    void update(std::span<const std::byte> bytes) { digest_.update(bytes), length_ += bytes.size(); }
    ContentId finish() const { return ContentId::from(digest_.digest()); }    // of all given so far
    std::uint64_t length() const { return length_; }

private:
    sha256::Hasher digest_;
    std::uint64_t  length_ { 0 };
};

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

constexpr std::string_view kAlgorithm = "sha256:";

}  // namespace

ContentId ContentId::of(std::span<const std::byte> bytes) {
    ContentHash hash;
    hash.update(bytes);
    return hash.finish();
}

ContentId ContentId::of(std::string_view bytes) { return of(std::as_bytes(std::span{bytes})); }

ContentId ContentId::from(const std::array<std::uint32_t, 8>& digest) {
    ContentId id;
    id.text_ = kAlgorithm;
    for (const auto word : digest) id.text_ += std::format("{:08x}", word);
    return id;
}

std::optional<ContentId> ContentId::parse(std::string_view text) {
    if (text.size() != kAlgorithm.size() + 64 || !text.starts_with(kAlgorithm)) return std::nullopt;
    const auto digit = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); };
    if (!std::ranges::all_of(text.substr(kAlgorithm.size()), digit)) return std::nullopt;
    ContentId id;
    id.text_ = text;
    return id;
}

}  // namespace luban::xfs
