// 星光·魔焰猩猩（4649）魂印 2237：星火之灼。个人双攻及物攻/特攻子句待补。
// 证据：effect_icon 1849 / effect_des 270，https://github.com/SeerAPI/seer-unity-assets
#include "starlight_marks.h"

namespace {
constexpr auto kMark = starlight::Mark::Fire;
constexpr int kMarkId = starlight::mark_id(kMark);
}  // namespace

SOUL_PROGRAM(kMarkId,
             {SoulMarkNodeRef(State::OPERATION_ENTER_EXIT_STAGE, &starlight::on_enter<kMark>,
                              /*once=*/false, /*early=*/true, SoulScope::STAGE),
              SoulMarkNodeRef(State::BATTLE_FIRST_SKILL_EFFECT, &starlight::after_attack_use<kMark>),
              SoulMarkNodeRef(State::BATTLE_SECOND_SKILL_EFFECT, &starlight::after_attack_use<kMark>)});
