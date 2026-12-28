// K507 · SKILL_EFFECT(1506)，2026-11-24：非龙系对手门的固定量自身恢复。
// 模板短句锚点：「若对手不是龙系精灵则恢复自身{0}点体力」（args_num=1）。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets ，本区SQLite只读独立核对：
// 28356/33718纯链量500，37144纯链量400；35310=[1506,1131]，切片[500]+[200,300,300,400]。
// program/override/selection route均无本效果；现有注册表未含1506，parser顶层无此条件。
// 〔源: src/entities/skills.cpp:695-711〕
// 〔源: src/effects/effect_unit_parser.cpp:224-229〕
// 默认HIT分支的SKILL_EFFECT立即判门和回血，不注册未来窗、不改路由、不私记状态。
// 〔源: src/entities/skills.cpp:193-195〕
// 龙系沿K485兼容口径：两个临时属性槽均可存单/复合type_id；任一槽的组件含15即龙系。
// 真实工厂直接装入monster.type/type2，不保证复合属性已拆成两个单属性id。
// 〔源: src/entities/pet_factory.cpp:334-337〕
// 〔源: resources/moves_lib/k485_carry_2417_dragon_gate.cpp:138-139〕
// 〔源: resources/moves_lib/k485_carry_2417_dragon_gate.cpp:155-167〕
// 〔源: resources/moves_lib/k485_carry_2417_dragon_gate.cpp:205-208〕
// 插件无componentsOf的CoreApi桥，使用本次skill_types里15个含dragon的type_id集合；
// 场景以运行时组件表独立对照，官方新增龙复合类型时须同步。1506专属官方改系实测
// 尚缺：读当前临时视图是既有项目兼容口径，不把该选择包装为新的官方裁决。
// 恢复只经heal_amount：封疗、恢复修正、满血截断、实得事件由原语统一处理。
// 〔源: src/primitives/battle_primitives.cpp:1490-1495〕
// 〔源: src/primitives/battle_primitives.cpp:1521-1532〕
// 〔源: src/primitives/battle_primitives.cpp:1552-1557〕
// 场景 test/scenario/scenario_8960_k507_non_dragon_heal.cpp。

#include "common.h"

namespace {
bool contains_dragon(int type_id) {
    switch (type_id) {
        case 15: case 26: case 28: case 32: case 39: case 40: case 43: case 55:
        case 63: case 67: case 70: case 73: case 83: case 106: case 120:
            return true;
        default:
            return false;
    }
}
EffectResult effect_1506_non_dragon_heal(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 1506, args, "需要ctx");
    EFFECT_ARG_GUARD(args.int_args != nullptr && args.int_count >= 3, 1506, args,
                     "1506布局=[owner,target,固定回复量]");
    const int owner=args.int_args[0];
    const int target=args.int_args[1];
    const int amount=args.int_args[2];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target >= 0 && target <= 1 && owner != target,
                     1506, args, "需要不同侧owner/target");
    EFFECT_ARG_GUARD(amount >= 0, 1506, args, "固定回复量不可为负，0按原值消费");
    const auto& elements=ctx->ws.view_elementalAttributes[target];
    if (contains_dragon(elements[0]) || contains_dragon(elements[1])) {
        return EffectResult::kOk;
    }
    if (g_core && g_core->heal_amount) {
        (void)g_core->heal_amount(ctx, owner, amount);
    }
    return EffectResult::kOk;
}
} // namespace

SKILL_EFFECT(1506, effect_1506_non_dragon_heal)
