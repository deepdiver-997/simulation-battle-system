// 星光·丽莎布布（4647）魂印 2235：星芳之缠。个人按体力比较的子句待补。
// 证据：effect_icon 1847 / effect_des 268，https://github.com/SeerAPI/seer-unity-assets
#include "starlight_marks.h"

namespace {
constexpr auto kMark = starlight::Mark::Flora;
constexpr int kMarkId = starlight::mark_id(kMark);
}  // namespace

SOUL_PROGRAM(kMarkId,
             {SoulMarkNodeRef(State::OPERATION_ENTER_EXIT_STAGE, &starlight::on_enter<kMark>,
                              /*once=*/false, /*early=*/true, SoulScope::STAGE),
              SoulMarkNodeRef(State::BATTLE_FIRST_AFTER_ACTION, &starlight::after_attack_use<kMark>),
              SoulMarkNodeRef(State::BATTLE_SECOND_AFTER_ACTION, &starlight::after_attack_use<kMark>)});
