#ifndef SBS_DEFINITION_CACHE_H
#define SBS_DEFINITION_CACHE_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace definition_cache {

// Data/registry replacement is still a quiescent operation. Invalidation does
// not revoke definitions already held by a battle.
inline std::atomic<std::uint64_t> generation{1};
inline void invalidate() noexcept { generation.fetch_add(1, std::memory_order_release); }

inline constexpr std::size_t kDefaultCapacity = 512;

enum class Kind { Skill, Monster, SoulMark, SoulDisplay, Equip, Suit, EquipStat, CommonTrait };

struct Access {
    Kind kind;
    int id;  // -1 is the aggregate for this kind
    std::uint64_t hits;
    std::uint64_t misses;
    std::uint64_t evictions;
    std::uint64_t load_ns;
    // 预载快照快路的命中数（仅 aggregate 行有意义；只在 track_ids 诊断开关打开时计数，
    // 否则快路要为计数付出一次共享原子写，正是这条路径要避免的）。
    std::uint64_t snapshot_hits = 0;
};

// Diagnostics/bench controls: configure at a quiescent boundary. Clears all
// entries and counters; zero bypasses retention. Per-ID timing is opt-in.
void configure(std::size_t capacity, bool track_ids = false);
std::vector<Access> statistics();

}  // namespace definition_cache

#endif
