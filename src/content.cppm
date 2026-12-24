// luban.xfs.content: what bytes are called.
export module luban.xfs.content;

import std;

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
    void update(std::span<const std::byte> bytes);
    ContentId finish() const;                                        // of all given so far
    std::uint64_t length() const { return length_; }

private:
    std::array<std::uint32_t, 8> state_ {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                         0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::array<std::uint8_t, 64> part_ {};
    std::uint64_t                length_ { 0 };
};

}  // namespace luban::xfs

module :private;

namespace luban::xfs {

namespace {

// SHA-256 (FIPS 180-4).
constexpr std::array<std::uint32_t, 64> kRound {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

void block(std::array<std::uint32_t, 8>& state, std::span<const std::uint8_t, 64> bytes) {
    std::array<std::uint32_t, 64> w;
    for (std::size_t i = 0; i < 16; ++i)
        w[i] = std::uint32_t{bytes[4 * i]} << 24 | std::uint32_t{bytes[4 * i + 1]} << 16
             | std::uint32_t{bytes[4 * i + 2]} << 8 | std::uint32_t{bytes[4 * i + 3]};
    for (std::size_t i = 16; i < 64; ++i) {
        const auto x = w[i - 15], y = w[i - 2];
        w[i] = w[i - 16] + (std::rotr(x, 7) ^ std::rotr(x, 18) ^ (x >> 3)) + w[i - 7]
             + (std::rotr(y, 17) ^ std::rotr(y, 19) ^ (y >> 10));
    }
    auto [a, b, c, d, e, f, g, h] = state;
    for (std::size_t i = 0; i < 64; ++i) {
        const auto t = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + ((e & f) ^ (~e & g))
                     + kRound[i] + w[i];
        const auto u = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t; d = c; c = b; b = a; a = t + u;
    }
    const std::array<std::uint32_t, 8> add {a, b, c, d, e, f, g, h};
    for (std::size_t i = 0; i < 8; ++i) state[i] += add[i];
}

constexpr std::string_view kAlgorithm = "sha256:";

}  // namespace

void ContentHash::update(std::span<const std::byte> bytes) {
    for (std::size_t used = length_ % part_.size(); !bytes.empty(); used = 0) {
        const auto taken = std::min(bytes.size(), part_.size() - used);
        std::ranges::transform(bytes.first(taken), part_.begin() + static_cast<std::ptrdiff_t>(used),
                               [](std::byte b) { return std::to_integer<std::uint8_t>(b); });
        length_ += taken;
        bytes = bytes.subspan(taken);
        if (used + taken == part_.size()) block(state_, part_);
    }
}

ContentId ContentHash::finish() const {
    // The last block: a one bit, zeros, and the length in bits in its last eight bytes.
    auto state = state_;
    auto part  = part_;
    const auto used = static_cast<std::size_t>(length_ % part.size());
    std::fill(part.begin() + static_cast<std::ptrdiff_t>(used), part.end(), std::uint8_t{0});
    part[used] = 0x80;
    if (used >= 56) {
        block(state, part);
        part.fill(0);
    }
    const auto bits = length_ * 8;
    for (std::size_t i = 0; i < 8; ++i) part[63 - i] = static_cast<std::uint8_t>(bits >> (8 * i));
    block(state, part);
    return ContentId::from(state);
}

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
