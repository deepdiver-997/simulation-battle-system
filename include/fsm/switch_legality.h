#ifndef SBS_SWITCH_LEGALITY_H
#define SBS_SWITCH_LEGALITY_H

class BattleContext;

namespace battle_rules {

// Restricts voluntary switches only. Death replacement and forced expulsion
// use their own rules; a destination slot lock is a separate check.
bool is_active_switch_blocked(const BattleContext& ctx, int side);

}  // namespace battle_rules

#endif
