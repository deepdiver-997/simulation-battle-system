// K519 · 596（1参）：短句锚点“使用成功时，{0}%给予…任意一种”。
// 数据来源 https://github.com/SeerAPI/seer-unity-assets （2026-11-24只读核双表）。
// 16168=[596]/[100,38,40,20,40]，实际loader只取[100]；四个遗留尾参不是池/权重。
// 37228=[596,784]/[100]，784双表零参，完整链保留；本单不修库或loader。
// 〔源: docs_local/docs/05-任务清单/已收官/R组修复工单.md:28〕
// 〔源: src/db/official_data_repository.cpp:170-180〕
// “成功”沿普通HIT→镜像SKILL_EFFECT，不是使用事件（miss也有使用事件），不要求红伤。
// 〔源: src/entities/skills.cpp:193-195〕 〔源: src/entities/skills.cpp:290-292〕
// 同三异常小池先例74：Modern随机原语；596按模板顺序{冻伤5,中毒1,烧伤2}各一槽。
// 不是仅因异常名写死就套古早主动毒；此为既有同族建模，不冒称596官方对局实测。
// 〔源: resources/moves_lib/j_random_trio_anomaly.cpp:38-49〕
// 〔源: include/primitives/battle_primitives.h:50-54〕
// 一次正式CoreApi调用申报原始概率/Skill来源；整句一次概率、均匀挑一槽、免疫/抗性
// 不补抽全部交原语。底池不是不可被正式池改写票改变的池。无自掷、无私有窗/票/storage。
// 〔源: include/primitives/battle_primitives.h:174-191〕
// 〔源: src/primitives/battle_primitives.cpp:507-539〕
// 默认时长原语传-1，公共基点恒2；不把概率或遗留尾参挪作时长，不暗调公共契约。
// 〔源: include/primitives/battle_primitives.h:67-69〕
// 已知原语边界：显式0在闸门前早退，无法被0→100抬升/不发低概率事件；不在插件绕修。
// 〔源: src/primitives/battle_primitives.cpp:498-500〕

#include "common.h"

namespace {
EffectResult effect_596_random_trio_anomaly(BattleContext* ctx, const EffectArgs& args) {
    EFFECT_ARG_GUARD(ctx != nullptr, 596, args, "需要ctx");
    EFFECT_ARG_GUARD(args.int_args && args.int_count >= 3, 596, args,
                     "596布局=[owner,target,概率]");
    const int owner = args.int_args[0];
    const int target = args.int_args[1];
    const int chance = args.int_args[2];
    EFFECT_ARG_GUARD(owner >= 0 && owner <= 1 && target == 1 - owner, 596, args,
                     "需要对向双方");
    EFFECT_ARG_GUARD(chance >= 0 && chance <= 100, 596, args, "概率0..100");
    if (!g_core || !g_core->attach_random_anomalies) return EffectResult::kOk;
    const std::vector<int> pool{static_cast<int>(AbnormalStatusId::Frostbite),
                                static_cast<int>(AbnormalStatusId::Poison),
                                static_cast<int>(AbnormalStatusId::Burn)};
    (void)g_core->attach_random_anomalies(ctx, target, pool, /*count=*/1, chance,
                                          owner, ChanceSource::Skill);
    return EffectResult::kOk;
}
}  // namespace

SKILL_EFFECT(596, effect_596_random_trio_anomaly)
