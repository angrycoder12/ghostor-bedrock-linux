#pragma once
#include <Windows.h>
#include <cstdint>
#include <array>
#include <algorithm>
#include <optional>
#include <cstring>

namespace utility::integration::players {
// Observations are scoped to a native simulation or crosshair callback.
// Never retain game objects on the overlay thread.
using Address = std::uintptr_t;
constexpr std::uint32_t player = 0xF95D258F, server = 0x122C9226, remote = 0x80C5C301;
constexpr std::uint32_t unique = 0x18F957AF, runtime = 0xFC0DBBB5;
constexpr std::uint32_t shape = 0xBAC1B3CF, state = 0x1B5D5238;
constexpr std::uint32_t index_mask = 0x3FFFFu;

inline bool copy(Address address, void* target, std::size_t bytes) noexcept {
    if (address < 0x10000 || !bytes || address > 0x7FFFFFFFFFFFULL - bytes) return false;
    SIZE_T n{};
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), target, bytes, &n) && n == bytes;
}
template<class T> std::optional<T> load(Address address) noexcept {
    T value{};
    if (!copy(address, &value, sizeof(value))) return {};
    return value;
}
struct Entity {
    Address registry;
    std::uint32_t id;
};
struct Range { Address begin, end; };
struct Record { Address next; std::uint32_t type, padding; Address pool, owner; };
static_assert(sizeof(Record) == 32);
struct Pools {
    Address players{}, servers{}, remotes{}, unique_ids{}, runtime_ids{}, shapes{}, states{};

    // The registry's packed map is contiguous. Fetch small batches instead
    // of thousands of individual Wine memory queries per rendered frame.
    bool collect(Address registry, bool visual) noexcept {
        const auto range = load<Range>(registry + 0x68);
        if (!range || !range->begin || range->end <= range->begin ||
            range->end - range->begin > 4096 * sizeof(Record) ||
            (range->end - range->begin) % sizeof(Record)) return false;
        std::array<Record, 64> records;
        for (auto at = range->begin; at < range->end;) {
            const auto bytes = (std::min)(range->end - at, sizeof(records));
            if (!copy(at, records.data(), bytes)) return false;
            for (std::size_t i = 0; i < bytes / sizeof(Record); ++i) {
                const auto& r = records[i];
                switch (r.type) {
                case player: players = r.pool; break;
                case server: servers = r.pool; break;
                case remote: remotes = r.pool; break;
                case unique: unique_ids = r.pool; break;
                case runtime: runtime_ids = r.pool; break;
                case shape: shapes = r.pool; break;
                case state: states = r.pool; break;
                }
            }
            at += bytes;
            if (visual ? (players && shapes) :
                (players && servers && unique_ids && runtime_ids)) break;
        }
        return players && (visual ? shapes != 0 : unique_ids || runtime_ids);
    }
};
inline std::optional<std::uint32_t> checked_slot(std::uint32_t id, std::uint32_t packed) noexcept {
    if ((id & ~index_mask) == ~index_mask || (packed ^ (id & ~index_mask)) >= index_mask) return {};
    return packed & index_mask;
}
inline std::optional<std::uint32_t> slot(Address pool, std::uint32_t id) noexcept {
    if (!pool || (id & ~index_mask) == ~index_mask) return {};
    const auto sparse = load<Range>(pool + 8);
    const auto page_index = (id & index_mask) >> 11;
    if (!sparse || !sparse->begin || sparse->end < sparse->begin ||
        sparse->end - sparse->begin > 8192 || page_index >= (sparse->end - sparse->begin) / 8) return {};
    const auto page = load<Address>(sparse->begin + page_index * 8);
    if (!page || !*page) return {};
    const auto packed = load<std::uint32_t>(*page + (id & 2047u) * 4);
    if (!packed) return {};
    return checked_slot(id, *packed);
}
template<class T> std::optional<T> component(Address pool, std::uint32_t id) noexcept {
    const auto index = slot(pool, id);
    if (!index) return {};
    const auto pages = load<Range>(pool + 0x50);
    if (!pages || !pages->begin || pages->end <= pages->begin ||
        (*index >> 7) >= (pages->end - pages->begin) / 8) return {};
    const auto page = load<Address>(pages->begin + (*index >> 7) * 8);
    if (!page || !*page) return {};
    return load<T>(*page + (*index & 127u) * sizeof(T));
}
struct Identity {
    std::uint64_t persistent{}, session{};
    bool matches(const Identity& other) const noexcept {
        bool matched = false;
        if (persistent && other.persistent) {
            if (persistent != other.persistent) return false;
            matched = true;
        }
        if (session && other.session) {
            if (session != other.session) return false;
            matched = true;
        }
        return matched;
    }
};
inline Identity identity(const Pools& pools, std::uint32_t id) noexcept {
    auto value = [id](Address pool) {
        const auto n = component<std::uint64_t>(pool, id).value_or(0);
        return n == UINT64_MAX ? std::uint64_t{} : n;
    };
    return {value(pools.unique_ids), value(pools.runtime_ids)};
}
}
