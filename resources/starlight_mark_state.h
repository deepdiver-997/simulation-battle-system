#ifndef SBS_STARLIGHT_MARK_STATE_H
#define SBS_STARLIGHT_MARK_STATE_H

#include <any>
#include <fsm/battleContext.h>

namespace starlight {

enum class Mark { Flora = 2235, Sea = 2236, Fire = 2237 };

constexpr int mark_id(Mark mark) { return static_cast<int>(mark); }
constexpr int expiry_key(Mark mark) { return mark_id(mark) * 100 + 2; }

inline int stage_int(const ElfPet& pet, int key) {
    const auto it = pet.on_stage_storage.find(key);
    if (it == pet.on_stage_storage.end()) return 0;
    const auto* value = it->second.get_if<int>();
    return value ? *value : 0;
}

// Shared with moves_lib: only a value in the current bearer's stage storage is authoritative.
inline bool has_mark(const BattleContext& ctx, int bearer, Mark mark) {
    if (bearer < 0 || bearer > 1) return false;
    const int slot = ctx.on_stage[bearer];
    const auto& roster = ctx.seerRobot[bearer].elfPets;
    return slot >= 0 && slot < static_cast<int>(roster.size())
        && stage_int(roster[slot], expiry_key(mark)) > ctx.roundCount;
}

}  // namespace starlight

#endif
