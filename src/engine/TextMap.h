#pragma once
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

// Unreal 5.3's TMap<FString, FText> as it lies in memory, with the one operation the mod needs: add a key.
// The game keeps the texts a player typed in such a map and writes it into every save.
// Everything is checked against the live map first. A layout or hash that differs is never written to.
namespace textmap
{
struct Element
{
    wchar_t *key;
    std::int32_t keyCount, keyMax; // the count includes the terminator
    alignas(8) std::byte text[0x18];
    std::int32_t next, bucket;
};
static_assert(sizeof(Element) == 0x30 && offsetof(Element, text) == 0x10 && offsetof(Element, next) == 0x28);
// An unused element holds its neighbours in the free list instead.
struct FreeLink
{
    std::int32_t previous, next;
};
struct Map
{
    Element *data;
    std::int32_t count, capacity;
    std::uint32_t inlineBits[4];
    std::uint32_t *heapBits;
    std::int32_t bitCount, bitCapacity;
    std::int32_t firstFree, freeCount;
    std::int32_t inlineBucket, pad0;
    std::int32_t *heapBuckets;
    std::int32_t bucketCount, pad1;

    std::uint32_t *bits() { return heapBits ? heapBits : inlineBits; }
    std::int32_t *buckets() { return heapBuckets ? heapBuckets : &inlineBucket; }
    bool used(std::int32_t i) { return bits()[i / 32] >> (i % 32) & 1; }
};
static_assert(sizeof(Map) == 0x50 && offsetof(Map, firstFree) == 0x30 && offsetof(Map, bucketCount) == 0x48);

// GetTypeHash(FString): a case-insensitive CRC over both bytes of every character.
inline std::uint32_t hash(std::wstring_view key)
{
    static constexpr auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i)
        {
            auto c = i << 24;
            for (int bit = 0; bit < 8; ++bit)
                c = c << 1 ^ (c >> 31 ? 0x04C11DB7u : 0u);
            t[i] = c;
        }
        return t;
    }();
    std::uint32_t h = 0;
    for (auto c : key)
    {
        const auto upper = static_cast<std::uint16_t>(c >= L'a' && c <= L'z' ? c - 32 : c);
        h = h >> 8 ^ table[(h ^ upper) & 0xff];
        h = h >> 8 ^ table[(h ^ upper >> 8) & 0xff];
    }
    return h;
}
inline std::wstring_view key(const Element &e)
{
    return {e.key, static_cast<std::size_t>(e.keyCount - 1)};
}

// Every element must sit in the bucket our hash gives it and every chain must end.
inline bool valid(Map &m)
{
    constexpr std::int32_t limit = 1 << 20;
    if (m.count < 0 || m.count > m.capacity || m.capacity > limit || m.bitCount != m.count ||
        m.bitCapacity < m.bitCount || (!m.heapBits && m.bitCapacity != 128) || m.freeCount < 0 ||
        m.freeCount > m.count || (m.count && !m.data) || m.bucketCount < 0 || m.bucketCount > limit ||
        (m.bucketCount && !std::has_single_bit(static_cast<std::uint32_t>(m.bucketCount))) ||
        (m.bucketCount > 1 && !m.heapBuckets))
        return false;
    std::int32_t live = 0, linked = 0;
    for (std::int32_t i = 0; i < m.count; ++i)
    {
        if (!m.used(i))
            continue;
        const auto &e = m.data[i];
        if (!m.bucketCount || !e.key || e.keyCount < 2 || e.keyCount > e.keyMax || e.keyCount > 4096 ||
            e.key[e.keyCount - 1] || e.bucket != static_cast<std::int32_t>(hash(key(e)) & (m.bucketCount - 1)))
            return false;
        ++live;
    }
    if (live != m.count - m.freeCount)
        return false;
    for (std::int32_t b = 0; b < m.bucketCount; ++b)
        for (auto i = m.buckets()[b]; i != -1; i = m.data[i].next)
            if (i < 0 || i >= m.count || !m.used(i) || m.data[i].bucket != b || ++linked > live)
                return false;
    auto free = m.firstFree;
    for (std::int32_t i = 0; i < m.freeCount; ++i)
    {
        if (free < 0 || free >= m.count || m.used(free))
            return false;
        free = reinterpret_cast<const FreeLink &>(m.data[free]).next;
    }
    return linked == live;
}
inline Element *find(Map &m, std::wstring_view wanted)
{
    for (std::int32_t i = 0; i < m.count; ++i)
        if (m.used(i) && m.data[i].keyCount == static_cast<std::int32_t>(wanted.size()) + 1 &&
            key(m.data[i]) == wanted)
            return &m.data[i];
    return nullptr;
}

// Adds a key that is not there yet to a map that passed valid(). The text comes back zeroed for the caller to
// construct. Resize is the game's own allocator: void *(void *old, std::size_t bytes), nullptr when out of memory.
// Nothing in the map changes before the last allocation has succeeded.
template <class Resize> Element *add(Map &m, std::wstring_view name, Resize &&resize)
{
    const auto chars = static_cast<std::int32_t>(name.size()) + 1;
    auto *copy = static_cast<wchar_t *>(resize(nullptr, chars * sizeof(wchar_t)));
    if (!copy)
        return nullptr;
    std::memcpy(copy, name.data(), name.size() * sizeof(wchar_t));
    copy[name.size()] = 0;
    if (!m.freeCount && m.count == m.bitCapacity)
    {
        const auto words = m.bitCapacity / 32, more = words * 2;
        auto *bits = static_cast<std::uint32_t *>(resize(m.heapBits, more * sizeof(std::uint32_t)));
        if (!bits)
        {
            resize(copy, 0);
            return nullptr;
        }
        if (!m.heapBits)
            std::memcpy(bits, m.inlineBits, sizeof(m.inlineBits));
        std::memset(bits + words, 0, (more - words) * sizeof(std::uint32_t));
        m.heapBits = bits;
        m.bitCapacity = more * 32;
    }
    if (!m.freeCount && m.count == m.capacity)
    {
        const auto more = m.capacity + m.capacity / 2 + 4;
        auto *data = static_cast<Element *>(resize(m.data, more * sizeof(Element)));
        if (!data)
        {
            resize(copy, 0);
            return nullptr;
        }
        m.data = data;
        m.capacity = more;
    }
    std::int32_t index = m.count;
    if (m.freeCount)
    {
        index = m.firstFree;
        m.firstFree = reinterpret_cast<const FreeLink &>(m.data[index]).next;
        if (--m.freeCount)
            reinterpret_cast<FreeLink &>(m.data[m.firstFree]).previous = -1;
    }
    else
        m.bitCount = ++m.count;
    if (!m.bucketCount)
    {
        m.bucketCount = 1;
        m.buckets()[0] = -1;
    }
    auto &e = m.data[index];
    std::memset(&e, 0, sizeof(e));
    e.key = copy;
    e.keyCount = e.keyMax = chars;
    e.bucket = static_cast<std::int32_t>(hash(name) & (m.bucketCount - 1));
    e.next = m.buckets()[e.bucket];
    m.buckets()[e.bucket] = index;
    m.bits()[index / 32] |= 1u << (index % 32);
    return &e;
}
} // namespace textmap
