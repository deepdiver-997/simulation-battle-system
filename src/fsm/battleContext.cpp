#include <fsm/battleContext.h>
#include <effects/display_registry.h>
#include <fsm/battleFsm.h>
#include <fsm/switch_legality.h>
#include <entities/soul_mark_manager.h>
#include <primitives/battle_primitives.h>

#include <algorithm>
#include <cstring>
#include <numerical-calculation/calculation.h>
#include <iostream>
#include <sstream>
#include <utility>

namespace {

constexpr std::array<State, 40> kLinearStateOrder = {
    State::GAME_START,
    State::OPERATION_ENTER_EXIT_STAGE,
    State::OPERATION_CHOOSE_SKILL_MEDICAMENT,
    State::OPERATION_PROTECTION_MECHANISM_1,
    State::OPERATION_ENTER_STAGE,
    State::BATTLE_ROUND_START,
    State::BATTLE_FIRST_MOVE_RIGHT,
    State::BATTLE_FIRST_ACTION_START,
    State::BATTLE_FIRST_BEFORE_SKILL_HIT,
    State::BATTLE_FIRST_ON_SKILL_HIT,
    State::BATTLE_FIRST_SKILL_EFFECT,
    State::BATTLE_FIRST_ATTACK_DAMAGE,
    State::BATTLE_FIRST_AFTER_ACTION,
    State::BATTLE_FIRST_ACTION_END,
    State::BATTLE_FIRST_AFTER_ACTION_END,
    State::BATTLE_FIRST_EXTRA_ACTION,
    State::BATTLE_FIRST_MOVER_DEATH,
    State::BATTLE_SECOND_ACTION_START,
    State::BATTLE_SECOND_BEFORE_SKILL_HIT,
    State::BATTLE_SECOND_ON_SKILL_HIT,
    State::BATTLE_SECOND_SKILL_EFFECT,
    State::BATTLE_SECOND_ATTACK_DAMAGE,
    State::BATTLE_SECOND_AFTER_ACTION,
    State::BATTLE_SECOND_ACTION_END,
    State::BATTLE_SECOND_AFTER_ACTION_END,
    State::BATTLE_SECOND_EXTRA_ACTION,
    State::BATTLE_ROUND_END,
    State::BATTLE_SECOND_MOVER_DEATH,
    State::BATTLE_OLD_ROUND_END_1,
    State::BATTLE_ROUND_REDUCTION_ALL_ROUND_MINUS,
    State::BATTLE_ROUND_REDUCTION_NEW_ROUND_END,
    State::BATTLE_OLD_ROUND_END_2,
    State::BATTLE_DEATH_TIMING,
    State::BATTLE_DEFEAT_STATUS,
    State::BATTLE_OPPONENT_DEFEAT_STATUS,
    State::BATTLE_NEW_DEFEAT_MECHANISM,
    State::OPERATION_PROTECTION_MECHANISM_2,
    State::BATTLE_AFTER_DEFEATED,
    State::CHOOSE_AFTER_DEATH,
    State::BATTLE_AFTER_DEFEATING_OPPONENT,
};

std::size_t find_state_index(State state) {
    const auto it = std::find(kLinearStateOrder.begin(), kLinearStateOrder.end(), state);
    if (it == kLinearStateOrder.end()) {
        return kLinearStateOrder.size();
    }
    return static_cast<std::size_t>(std::distance(kLinearStateOrder.begin(), it));
}

TimedBucket& bucket_for(BattleContext* ctx, EffectContainer container) {
    switch (container) {
        case EffectContainer::SoulMark: return ctx->soul_mark_effects;
        case EffectContainer::Set:      return ctx->suit_effects;
        case EffectContainer::Skill:    break;
    }
    return ctx->skills_effects;
}

const TimedBucket& bucket_for(const BattleContext* ctx, EffectContainer container) {
    switch (container) {
        case EffectContainer::SoulMark: return ctx->soul_mark_effects;
        case EffectContainer::Set:      return ctx->suit_effects;
        case EffectContainer::Skill:    break;
    }
    return ctx->skills_effects;
}

// 时点桶的执行逻辑已移入 TimedBucket::execute_at（src/effects/timed_bucket.cpp）。

constexpr std::uint32_t kMaxChanceWeight = 2147483646u; // Size of the nonzero MINSTD cycle.
// Legacy modulo includes the zero ticket emitted by some seeds and may use the full domain.
constexpr std::uint32_t kMaxLegacyRangeWidth = kMaxChanceWeight + 1;

std::uint32_t range_width(int low, int high) {
    const auto width = static_cast<std::int64_t>(high) - low + 1;
    if (width < 1 || width > kMaxLegacyRangeWidth)
        throw std::invalid_argument("chance range does not fit a single RNG ticket");
    return static_cast<std::uint32_t>(width);
}

std::array<ChanceOption, 2> percent_options(int percent) {
    return {ChanceOption{1, static_cast<std::uint32_t>(percent)},
            ChanceOption{0, static_cast<std::uint32_t>(100 - percent)}};
}

} // namespace

std::uint32_t BattleContext::draw_chance_ticket(ChanceTicket ticket) noexcept {
    if (auto& replay = binary_chance_replay) {
        auto& count = ticket == ChanceTicket::Semantic ? replay->classified_draws : replay->sampled_draws;
        ++count;
    }
    return rng_.next();
}

void BattleContext::latch_chance_error() noexcept {
    if (auto& replay = binary_chance_replay; replay && !replay->control_error)
        replay->control_error = std::current_exception();
}

int BattleContext::sample_red_damage_variance() noexcept {
    return 217 + static_cast<int>(draw_chance_ticket(ChanceTicket::SampleOnly) % 39);
}

int BattleContext::sample_legacy_range(int low, int high, ChanceSingleton singleton) {
    const auto width = range_width(low, high);
    if (width == 1 && singleton == ChanceSingleton::SkipDraw) return low;
    return low + static_cast<int>(draw_chance_ticket(ChanceTicket::SampleOnly) % width);
}

int BattleContext::choose_legacy_range(int low, int high, ChancePoint site, ChanceSingleton singleton) try {
    const auto width = range_width(low, high);
    if (width == 1 && singleton == ChanceSingleton::SkipDraw) return low;
    const auto sample = [&] { return low + static_cast<int>(draw_chance_ticket(ChanceTicket::Semantic) % width); };
    auto* resolver = binary_chance_replay ? binary_chance_replay->weighted_resolver : nullptr;
    if (!resolver || width == 1) return sample();
    site.round = roundCount;
    site.state = currentState;
    site.draw = ChanceDraw::LegacyModulo;
    site.options.clear();
    site.range = ChanceRange{low, high};
    if (!resolver->should_enumerate(site)) {
        const int sampled = sample();
        resolver->record_sample(site, sampled);
        return sampled;
    }
    const int forced = resolver->choose(site);
    if (forced < low || forced > high)
        throw BinaryChanceMismatch("forced outcome is outside the chance range");
    (void)sample();
    return forced;
} catch (const BinaryChanceNeeded&) {
    latch_chance_error();
    throw;
} catch (const BinaryChanceMismatch&) {
    latch_chance_error();
    throw;
}

bool BattleContext::roll_legacy_gate(int pass, int total, ChancePoint site, ChanceSingleton singleton) {
    if (total <= 0) throw std::invalid_argument("chance gate requires a positive denominator");
    pass = std::clamp(pass, 0, total);
    const ChanceOption options[] = {{1, static_cast<std::uint32_t>(pass)},
                                    {0, static_cast<std::uint32_t>(total - pass)}};
    return choose_legacy_slot(options, std::move(site), singleton) == 1;
}

int BattleContext::choose_legacy_slot(std::span<const ChanceOption> options, ChancePoint site,
                                     ChanceSingleton singleton) {
    return choose_weighted(options, site, singleton, ChanceDraw::LegacyModulo);
}

int BattleContext::choose_legacy_rejection_slot(std::span<const ChanceOption> options, ChancePoint site) {
    return choose_weighted(options, site, ChanceSingleton::ConsumeDraw, ChanceDraw::LegacySlotRejection);
}

int BattleContext::choose_weighted(std::span<const ChanceOption> options, ChancePoint& site,
                                   ChanceSingleton singleton, ChanceDraw draw) {
    return choose_weighted_impl(options, &site, singleton, draw);
}

int BattleContext::sample_weighted(std::span<const ChanceOption> options,
                                   ChanceSingleton singleton, ChanceDraw draw) {
    return choose_weighted_impl(options, nullptr, singleton, draw);
}

int BattleContext::choose_weighted_impl(std::span<const ChanceOption> options, ChancePoint* site,
                                        ChanceSingleton singleton, ChanceDraw draw) try {
    constexpr auto max_total = kMaxChanceWeight;
    const bool reject_disabled = draw == ChanceDraw::LegacySlotRejection;
    if (reject_disabled && options.size() > kMaxLegacyRangeWidth)
        throw std::invalid_argument("chance pool does not fit a single RNG ticket");
    std::uint32_t total = 0;
    std::size_t positive = 0;
    int sole_id = 0;
    for (std::size_t i = 0; i < options.size(); ++i) {
        const auto [id, weight] = options[i];
        if (reject_disabled && weight > 1)
            throw std::invalid_argument("rejection slots must be enabled or disabled");
        // Sites have small candidate lists; no hash set/allocation on the ordinary path.
        for (std::size_t j = 0; j < i; ++j)
            if (options[j].id == id) throw std::invalid_argument("duplicate chance option ID");
        if (weight > max_total - total) throw std::invalid_argument("chance weight total exceeds RNG range");
        total += weight;
        if (weight != 0) {
            ++positive;
            sole_id = id;
        }
    }
    if (positive == 0) throw std::invalid_argument("chance site needs a positive-weight option");
    auto* replay = site && binary_chance_replay ? &*binary_chance_replay : nullptr;
    // Count only draws performed here, not draws a resolver or effect makes separately.
    const auto ticket_kind = site ? ChanceTicket::Semantic : ChanceTicket::SampleOnly;
    const auto next_ticket = [&]() noexcept { return draw_chance_ticket(ticket_kind); };
    const auto sample_ticket = [&](std::span<const ChanceOption> candidates) -> std::uint32_t {
        if (reject_disabled) {
            std::size_t index;
            do { index = next_ticket() % candidates.size(); } while (!candidates[index].weight);
            return static_cast<std::uint32_t>(index);
        }
        auto r = next_ticket();
        if (draw == ChanceDraw::Uniform) {
            const auto limit = max_total - max_total % total;
            while (r == 0 || r > limit) r = next_ticket();
        }
        return r % total;
    };
    if (positive == 1) {
        if (reject_disabled) (void)sample_ticket(options); // The old full pool can still reject a ticket.
        else if (singleton == ChanceSingleton::ConsumeDraw) (void)next_ticket();
        return sole_id;
    }

    const auto sample_id = [&](std::span<const ChanceOption> candidates) {
        auto ticket = sample_ticket(candidates);
        if (reject_disabled) return candidates[ticket].id;
        for (auto option : candidates) {
            if (ticket < option.weight) return option.id;
            ticket -= option.weight;
        }
        throw std::logic_error("validated chance intervals do not cover the draw");
    };
    // A native two-slot choice is not a bool, even if its IDs happen to be 0 and 1.
    const bool legacy_binary = replay && site->kind == ChanceSiteKind::ParsedPercent &&
                               options.size() == 2 && options[0].id == 1 && options[1].id == 0 &&
                               total == 100 && static_cast<int>(options[0].weight) == site->percent;
    if (replay && (replay->weighted_resolver || legacy_binary)) {
        site->round = roundCount;
        site->state = currentState;
        site->draw = draw;
        site->range.reset();
        // Snapshot only on replay. The input span may itself refer to site->options.
        site->options = std::vector<ChanceOption>(options.begin(), options.end());

        int forced;
        if (auto* resolver = replay->weighted_resolver) {
            if (!resolver->should_enumerate(*site)) {
                const int sampled = sample_id(site->options);
                resolver->record_sample(*site, sampled);
                return sampled;
            }
            forced = resolver->choose(*site);
        } else if (replay->resolver) {
            forced = replay->resolver->choose(*site);
        } else {
            if (replay->cursor == replay->prefix.size()) throw BinaryChanceNeeded{*site};
            if (replay->cursor > replay->prefix.size() || replay->prefix[replay->cursor].point != *site)
                throw BinaryChanceMismatch("binary chance prefix does not match the parsed roll site");
            forced = replay->prefix[replay->cursor++].outcome;
        }
        for (auto option : site->options) {
            if (option.id == forced && option.weight != 0) {
                (void)sample_ticket(site->options);  // Match even the natural path's rejected tickets.
                return forced;
            }
        }
        throw BinaryChanceMismatch("forced outcome is not a positive-weight option at this site");
    }

    return sample_id(options);
} catch (const BinaryChanceNeeded&) {
    if (site) latch_chance_error();
    throw;
} catch (const BinaryChanceMismatch&) {
    if (site) latch_chance_error();
    throw;
}

bool BattleContext::roll_binary_percent(int percent, BinaryChancePoint& site, ChanceSiteKind kind) {
    site.kind = kind;
    site.percent = std::clamp(percent, 0, 100);
    return choose_weighted(percent_options(site.percent), site, ChanceSingleton::SkipDraw,
                           ChanceDraw::LegacyModulo) == 1;
}

bool BattleContext::sample_percent(int percent) {
    return sample_weighted(percent_options(std::clamp(percent, 0, 100)), ChanceSingleton::SkipDraw,
                           ChanceDraw::LegacyModulo) == 1;
}

BattleContext::BattleContext(IControlBlock* control_block, const SeerRobot robots[], SbsRng rng)
    : rng_(rng)
    , m_fsm(nullptr)
    , seerRobot{robots[0], robots[1]}
    , roundCount(0)
    , uuid(std::chrono::system_clock::now().time_since_epoch().count())
    , currentState(State::GAME_START)
    , failed_attempts(0)
    , control_block_(control_block)
    , current_player_id_(0)
    , roundChoice(ws.roundChoice)
    , lastActionType(ws.lastActionType)
    , lastActionIndex(ws.lastActionIndex)
    , preemptive_right(ws.preemptive_right)
    , damage_reduce_flat(ws.damage_reduce_flat)
    , damage_reduce_add(ws.damage_reduce_add)
    , damage_reduce_mul(ws.damage_reduce_mul)
    , damage_add_extra_mul(ws.damage_add_extra_mul)
    , pendingDamage(ws.pendingDamage)
    , resolvedDamage(ws.resolvedDamage)
    , resolvedPink(ws.resolvedPink)
{}

BattleContext::BattleContext(IControlBlock* control_block, const SeerRobot robots[],
                             bool pvp_battle, std::optional<unsigned int> seed)
    : BattleContext(control_block, robots, SbsRng(seed ? *seed : static_cast<unsigned int>(sbs_rand_state()))) {
    is_pvp_battle = pvp_battle;
    // Normal rooms retain their initial wire buffer. The clone-only base path
    // leaves it empty: blueprint materialization will transfer the exact buffer.
    m_buffer.resize(1024);
    // 装备/套装静态数据：穿戴清单从机器人原样拷入，激活套装与数值加成在此一次算定
    // （战斗中只读）。空穿戴清单不触 DB（场景测试/旧协议零开销）。
    for (int side = 0; side < 2; ++side) {
        worn_equipment[side] = robots[side].equip_item_ids;
        if (!worn_equipment[side].empty()) {
            resolve_equipment(side);
        }
    }
    init_battle();
}

BattleContext::~BattleContext() {
}

void BattleContext::init_battle() {
    // 初始化逻辑
    on_stage[0] = 0;
    on_stage[1] = 0;
    // 登场特性槽：首发两只的特性从 pet 数据拷入 context（查询/行为函数读槽）
    sync_on_stage_trait(0);
    sync_on_stage_trait(1);
    elf_element_view_bound_slot[0] = -1;  // 首回合 sync 时从 pet.elementalAttributes 基线系别
    elf_element_view_bound_slot[1] = -1;
    clear_all_on_stage_abnormal_statuses();
    reset_operation_collection();
    roundChoice[0][0] = -1;
    roundChoice[0][1] = -1;
    roundChoice[1][0] = -1;
    roundChoice[1][1] = -1;
    install_default_damage_reduction();
    install_default_damage_block();
    install_default_damage_amp();
    install_default_damage_amp_extra();
    install_default_damage_guard_detect();
    install_default_damage_floor();
    pink_damage_pipeline_.clear();
    install_default_pink_mitigation();
    // ⚠️ 必须排在 `pink_damage_pipeline_.clear()` **之后**：本函数也往粉伤管线注册
    //    （星哲 34 的增粉），放在 clear 之前会被整条清掉——红伤侧不受影响（那边没有 clear）。
    install_default_abnormal_mods();   // 异常状态自带的增/减伤与增粉（2026-09-18）
    install_common_trait_effects(this);
    // 死亡归因初值 -1（"无来源"）。不能靠零初始化：0 是合法方 id，会被误读成"第 0 方击杀"。
    // clearAllEffects 也复位它（连续对局复用同一 context 的场景）。落血记录一并复位。
    // 低段抗性惩罚一并清零（曝印记线：印记插件负责战斗中写，这里只管对局复位）。
    for (int side = 0; side < 2; ++side) {
        for (int slot = 0; slot < 6; ++slot) {
            last_damage_actor[side][slot] = -1;
            last_landed_hit[side][slot] = {};
            anomaly_resist_low_penalty[side][slot] = 0;
        }
    }
    // 套装激活（2026-09-19 套装线接手收口）：把 active_suits 的程序展开为套装桶的
    // TEAM 常驻条目（全队、整场、不可抹除/屏蔽）。放在全部 install_* 之后：
    // 套装条目不经 clear/reset（只有 clearAllEffects 清，见 suit_effects 注释），
    // 位置只影响"和默认管线安装的相对序"——套装条目按 trigger_state 进桶，
    // 与 install_* 注册的默认管线节点各占各的桶位，无覆盖关系。
    // ⚠️ 空穿戴清单时 active_suits 为空 → 本调用零开销（Suit 构造都不发生）。
    activate_suits();

    // ── 携带类效果扫描（2026-09-19 迁入 init_battle，用户拍板"更早的 init 阶段更保险"）──
    // "携带此技能时魂印/专属特性…"族：loadSkills 装槽时已把 (effect_id, fn) 装进
    // Skills::carryEffects（加载期识别），这里只读槽位执行——授予改写票等（典型载荷
    // ANOMALY_POOL_MOD / 魂印参数改写票，见台账"携带类技能强化"行）。
    // ⚠️ 每场战斗只扫一次（BattleContext 构造期）；技能替换后的重扫待做。
    // 不按存活过滤：携带是 loadout 事实，效果体自判（需要宿主存活的自查）。
    for (int side = 0; side < 2; ++side) {
        for (int slot = 0; slot < 6; ++slot) {
            ElfPet& carry_pet = seerRobot[side].elfPets[slot];
            for (std::size_t skill_idx = 0; skill_idx < carry_pet.skills.size(); ++skill_idx) {
                Skills& carry_skill = carry_pet.skills[skill_idx];
                for (const auto& [effect_id, carry_fn] : carry_skill.carryEffects) {
                    carry_fn(this, side, static_cast<int>(skill_idx), effect_id);
                }
            }
        }
    }

    // ── 战前魂印补丁（两时段，2026-09-19）──
    // 快照段（PANEL_SNAPSHOT）：任何魂印面板修改之前，原始面板上做一次性判定（极战·
    // 阿尔斯兰的"攻击高于对手"族），结果自存 pet.soulmark_storage，后续时点直读。
    // 修改段（STAT_MODIFY）：快照段全部跑完后按注册序执行面板改写（无为觉者减半、
    // 卫岳双防改写族）——先执行的改写会被后执行的看到。
    // 两个注册表都扫：soul_plugin 的 flush 落 SoulMarkManager（soul_lib 通道），
    // EffectFactory 收核心侧/其他库的手动注册（086 携带先例同款）。每时段先
    // SoulMarkManager 后 EffectFactory——插件库先加载，其补丁先注册先执行。
    // 两段都放在携带扫描之后：改写票（loadout 层）先就位，魂印补丁（面板层）后落笔。
    SoulMarkManager::getInstance().run_pre_battle_patches(this, PreBattlePhase::PANEL_SNAPSHOT);
    EffectFactory::getInstance().run_pre_battle_patches(this, PreBattlePhase::PANEL_SNAPSHOT);
    SoulMarkManager::getInstance().run_pre_battle_patches(this, PreBattlePhase::STAT_MODIFY);
    EffectFactory::getInstance().run_pre_battle_patches(this, PreBattlePhase::STAT_MODIFY);
}

void BattleContext::install_default_pink_mitigation() {
    for (int owner = 0; owner < 2; ++owner) {
        // 粉伤免减只从"承受方"桶读。run 每阶段按 {actor, target} 各走一趟，
        // 因此回调里用 resolvedPink.target 判断当前桶 owner 是否为承受方。
        //
        // ① RESIST：**抗性免减粉伤** —— 链条第一位（流程图最左）。
        // ⚠️ 取整：官方算法是 `伤害量 − 伤害量×抗性`（乘法**向下**取整，L84），
        //    即 `final -= final * resist / 100`——写成"乘 (100-resist)/100"会因两次取整对不上。
        register_default_pink_effect(
            PinkDamagePhase::RESIST,
            owner,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                PinkDamageResolved& r = ctx->resolvedPink;
                if (r.target < 0 || r.target > 1 || bucket_owner != r.target) {
                    return;
                }
                if (r.final <= 0) {
                    return;
                }
                // 抗性按来源分型：FIXED 走固定抗性、百分比走百分比抗性（官方：暴击/固定/百分比）。
                // ⚠️ 读的是 ws **有效视图**而非 pet 本体——临时 buff 可修改抗性，
                //    视图基线由 sync_damage_resist_view 在回合开始/换宠重基。
                // ★ 三档读取（2026-11-22 三层模型，用户定稿）：
                //   ① SP④（kPierceResistBoost）→ base 底层（"无视抗性提升"= 回落本体）；
                //   ② 星皇之怒二段（ws.ignore_top_resist[actor]）→ base+mid 中层以下
                //     （官方观测推断：本体未开抗性 + 天尊buff 仍受二段粉伤 → 二段忽略
                //     **最上层**；旗标生命周期归星皇效果，本批只建查询口——
                //     pink_damage_pipeline.h:113 挂账）；
                //   ③ 常态 → eff（三层合成）。
                const bool resist_pierced =
                    r.actor >= 0 && r.actor <= 1
                    && ctx->rule_center_.has_attach_pierce(ctx, r.actor, kPierceResistBoost,
                                                           ctx->roundCount);
                const int kind_idx = (r.tier == PinkDamageTier::PERCENT) ? 2 : 1;
                int resist_pct;
                if (resist_pierced) {
                    resist_pct = ctx->ws.base_resist_pct[r.target][kind_idx];
                } else if (r.actor >= 0 && r.actor <= 1
                           && ctx->ws.ignore_top_resist[r.actor]) {
                    const int t_slot = ctx->on_stage[r.target];
                    resist_pct = std::clamp(
                        ctx->ws.base_resist_pct[r.target][kind_idx]
                            + ctx->ws.resist_mid_pct[r.target][t_slot][kind_idx],
                        0, 100);
                } else {
                    resist_pct = (r.tier == PinkDamageTier::PERCENT)
                        ? ctx->ws.eff_percent_resist_pct[r.target]
                        : ctx->ws.eff_fixed_resist_pct[r.target];
                }
                r.final -= r.final * resist_pct / 100;
                if (r.final < 0) {
                    r.final = 0;
                }
            }, BattleCallbackCopy::Audited);
        // ② IMMUNE：**免疫粉伤 / 免疫并反弹粉伤** —— 排在抗性**之后**（流程图第二个框）。
        //    ★ **免粉与"挡伤"走同一条路**（用户 2026-09-15 口径）：同一个 RuleCenter 免疫票据
        //      （`ImmunityType::PINK_DAMAGE`）、同一个 `is_immune` / `consume_immune` 消费点，
        //      与红伤 BLOCK 阶段的"次数型免伤"完全同构——不再另设 `pink_immune` 裸 bool。
        //    ★ **次数型免粉只挡一段**：多段粉 = N 次独立结算 → 只消费掉票据的 1 次，
        //      其余各段照常落到本体。窗口型/永久型（counts=0）则每段都查、每段都免。
        //    ⚠️ 免疫与"抗性 100% / 效果减粉"在下游检测里**不做区分**（都只是把 final 削到 0）。
        //    ⚠️ 「免疫并**反弹**粉伤」**未做**——反弹量应取抗性后的值（即此刻的 final）。
        register_default_pink_effect(
            PinkDamagePhase::IMMUNE,
            owner,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                PinkDamageResolved& r = ctx->resolvedPink;
                if (r.target < 0 || r.target > 1 || bucket_owner != r.target) {
                    return;
                }
                if (r.final <= 0) {
                    return;
                }
                // ★ ATTACH_PIERCE（2026-11-22 圣光灵神SP 2567④免粉穿透）：施加方持免粉位
                //   凭证 → 免粉票**本段不查不消费**，伤害照落本体。多段粉是 N 次独立结算
                //   → 每段各自判穿透（与次数型免粉"只挡一段"同构）。与格劳瑞 ARMOR_SUPPRESS
                //   盔遮蔽同型（持有方让对方防御票本段不触发），作用对象/时点不同。
                //   ⚠️ 「免疫并反弹粉伤」未实现（见下注）：反弹量=免疫量，被穿后无量不弹
                //   （语料 post497"无法附加免疫量的反弹粉"）——落地时反弹半边读本次免疫量，
                //   本穿透路径无需特判。
                if (r.actor >= 0 && r.actor <= 1
                    && ctx->rule_center_.has_attach_pierce(ctx, r.actor, kPiercePink,
                                                           ctx->roundCount)) {
                    return;
                }
                if (!ctx->is_immune(r.target, ImmunityType::PINK_DAMAGE, ctx->currentState)) {
                    return;
                }
                ctx->consume_immune(r.target, ImmunityType::PINK_DAMAGE, ctx->currentState);
                // 伤害类免疫成功事件（T5b 2026-10-21）：只在免疫票命中时发——
                // 4830 鲨鱼辣椒「对手免疫固定伤害则消除回合类」的检测点。
                //（红伤侧同款见 BLOCK 相；与 EVENT_ATTACK_BLOCKED 的分工见事件注释。）
                {
                    BattleEvent ev{EventType::EVENT_DAMAGE_IMMUNED, r.actor, r.target,
                                   r.final, static_cast<int>(ctx->currentState)};
                    ev.damage_kind = r.tier == PinkDamageTier::PERCENT
                                         ? static_cast<int>(DamageKind::PERCENT)
                                         : static_cast<int>(DamageKind::FIXED);
                    ctx->event_center_.emit(ev);
                }
                r.final = 0;
            }, BattleCallbackCopy::Audited);
        // ③ REDUCE_EXTRA：**百分比免减粉伤**（技能特效 + 魂印特效共用本阶段，乘法连乘）。
        //    排在抗性之后——L463 的乘算链 `×(1−抗性免减)×(1−技能特效免减)×(1−魂印特效免减)`。
        register_default_pink_effect(
            PinkDamagePhase::REDUCE_EXTRA,
            owner,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                PinkDamageResolved& r = ctx->resolvedPink;
                if (r.target < 0 || r.target > 1 || bucket_owner != r.target) {
                    return;
                }
                if (r.final <= 0) {
                    return;
                }
                r.final -= r.final * ctx->pink_reduce_pct[r.target] / 100;
                if (r.final < 0) {
                    r.final = 0;
                }
            }, BattleCallbackCopy::Audited);
        // 从这里开始接下来应该是：粉伤提升n% -> 粉转护罩检测点（目前没有这个效果要实现但是最好留着这个阶段） -> 粉转真（未受到粉伤）检测点 -> 消费护罩 -> 粉转真（免疫粉伤）检测点 -> 最终粉伤
        // 然后在抗性过后，后面的区间一直到最终粉伤都是星皇之怒二段无视的区间，也就是只用经过抗性减免就可以直接得到最终粉伤
        // ⑤ PINK_TO_HOOD：**粉转护罩 检测点**（挂在"粉伤提升 n%"之后、护罩之前）。
        //    ⚠️ **暂无生产者**——阶段先留着（用户 2026-09-15：目前没有这个效果要实现，但阶段要占位）。
        //       要接的时候：把本段转成护罩（`to_hood`）+ 终止后续（护罩不再吃这段）。
        //
        // ⑥ PINK_TO_TRUE_IMMUNE：**粉转真（免疫粉伤）检测点** —— 挂在**护罩之前**。
        //    ⚠️ **引擎不注册默认回调**（用户 2026-09-15 口径）：粉伤是**即时结算**的，
        //       谁的效果谁在 `deal_pink_damage` 返回后直接读 `ctx->resolvedPink` 就能判
        //       （`final <= 0 && absorbed == 0` = 被免疫/免减挡下），或往本阶段注册一条
        //       带自己条件的条目。曾经这里有一个 `ctx->pink_to_true[2]` 全局 bool——
        //       那会把一个效果附带的粉转真串给下一个无关的粉伤效果，已删。
        //    ⚠️ 因为检测点在护罩之前，这里转出的真伤**不消耗护罩**（真伤直通护盾/护罩）。
        //
        // ⑦ CAP：上限/锁伤（沧岚 2343「不超过此护盾的数值」）——**非流程图节点**，
        //    是本引擎为"受到的粉伤不超过X"一族留的槽；位置（护罩之前）待实测确认。
        //
        // ⑧ HOOD：**护罩免减粉伤**——**消费护罩**（流程图：算完抗性/免减/增粉/转护罩才扣护罩）。
        //    记 absorbed 供"护罩算不算受到伤害"判定；破罩发 EVENT_SHIELD_BROKEN。
        //    ⚠️ **扣体力不在这里**：管线只把值定形，扣血由 deal_damage 在管线之后统一做。
        register_default_pink_effect(
            PinkDamagePhase::HOOD,
            owner,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                PinkDamageResolved& r = ctx->resolvedPink;
                if (r.target < 0 || r.target > 1 || bucket_owner != r.target) {
                    return;
                }
                if (r.final <= 0) {
                    return;
                }
                // 攻击方可设 ws.ignore_shield[actor] 使本次伤害无视护盾/护罩响应（如无极圣武魂印）。
                const int actor = r.actor;
                if (actor >= 0 && actor <= 1 && ctx->ws.ignore_shield[actor]) {
                    return;
                }
                int broken = 0;
                const int remaining = ctx->getPet(r.target).hood_bank_.absorb(r.final, &broken);
                r.absorbed += r.final - remaining;
                r.final = remaining;
                if (broken > 0) {
                    ctx->event_center_.emit(
                        BattleEvent{EventType::EVENT_SHIELD_BROKEN, actor, r.target});
                }
            }, BattleCallbackCopy::Audited);
        // ⑨ PINK_TO_TRUE_UNHARMED：**粉转真（未受到粉伤）检测点** —— 挂在**护罩之后**。
        //    ★ 位置不能提前：要判"有没有受到粉伤"，必须等护罩消费完（护罩吃光 → 没落到本体）。
        //    ★ 这是个**给效果挂**的检测点（免粉补偿一族，L338 三类）：
        //      · 只看体力有没有降（类1）→ 本段此刻 `final <= 0` 即"没受到"，效果自行决定补什么；
        //      · 连护罩一起看（类2）→ 读 `r.absorbed`；
        //      · "体力变化 < n 点则触发"（类3）→ 读 `r.final`。
        //    ⚠️ 引擎自身**不在这里做任何事**——这里只是给效果留的挂钩；"免疫粉伤型"（见 ⑥）
        //       与"未受到粉伤型"是两条不同的判据，别混成一个开关。
        //    ⚠️ 此刻**体力还没扣**（扣血在管线之后）——要按"实际掉血"判的效果请挂
        //       `EVENT_TAKE_PINK_DAMAGE`（它只在真的扣到本体时才发）。
        //
        // ⑩ FINAL：**本次最终受到的粉伤**（终点读点）。
    }
}

void BattleContext::install_default_damage_reduction() {
    for (int owner = 0; owner < 2; ++owner) {
        // 减伤只从"防御方"的槽位读取。管线会先后走攻击方/防御方两个桶，
        // 因此回调里用 resolvedDamage.defenderId 判断当前桶 owner 是否为防御方，是才施加。
        // MITIGATE 类别 → 可被 damage_suppress_mask 抑制（如沧岚"挡伤失效"）。
        //
        // ① REDUCE_FLAT：**点数减伤**——官方减伤区顺序的第一位（L402「点数减伤——百分比减伤」）。
        //    先在裸伤上扣点数，再算百分比，与"反序"结果不同（(base-30)×0.5 vs base×0.5-30）。
        register_default_damage_effect(
            DamagePhase::REDUCE_FLAT,
            owner,
            DamageEffectCategory::MITIGATE,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                const int defender = ctx->resolvedDamage.defenderId;
                if (defender < 0 || defender > 1 || bucket_owner != defender) {
                    return;
                }
                int flat_sum = 0;
                for (int i = 0; i < 4; ++i) {
                    flat_sum += ctx->damage_reduce_flat[defender][i];
                }
                if (flat_sum == 0) {
                    return;
                }
                ctx->resolvedDamage.final = std::max(0, ctx->resolvedDamage.final - flat_sum);
            }, BattleCallbackCopy::Audited);
        // ② REDUCE_PCT：**百分比减伤**——加算槽求和（钳 100；2026-09-20 口径：叠加超 100% 修正为\n        //    100%——红伤归零，而不是整段减伤失效）
        //    + 乘算槽逐条连乘。实现在 Calculation::applyDamageReduction。
        register_default_damage_effect(
            DamagePhase::REDUCE_PCT,
            owner,
            DamageEffectCategory::MITIGATE,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                const int defender = ctx->resolvedDamage.defenderId;
                if (defender < 0 || defender > 1 || bucket_owner != defender) {
                    return;
                }
                ctx->resolvedDamage.final = Calculation::applyDamageReduction(
                    ctx->resolvedDamage.final,
                    ctx->damage_reduce_add[defender],
                    ctx->damage_reduce_mul[defender]
                );
            }, BattleCallbackCopy::Audited);
    }
}

// 链首受击快照（GUARD_DETECT 阶段）——把"增伤前"的伤害值记进 ws，供「受高伤/受低伤」一族魂印读。
//
// 为什么需要它（而不是让插件自己在攻击时点的桶里读 `resolvedDamage`）：
//   攻击伤害时点（`BATTLE_*_ATTACK_DAMAGE`）的桶**只跑当回合 mover 那一侧** ——
//   犀牛作为防守方、自己不是 mover 时根本不执行（谱尼虚无的注释早就点过这个坑）。
//   而伤害管线是双方都走的（每阶段先攻击方桶、再防守方桶），所以 GUARD_DETECT 挂在管线上
//   对"防守方"天然生效，且位置就在**增伤之前**（链首）。
//
// 为什么必须是"增伤前"：官方时点链是「犀牛魂印—通用增伤—693增伤—保底伤害—护盾」。
//   693 增伤（AMP_EXTRA）落在犀牛检测**之后** → 它把实际伤害顶过 350 时犀牛看不到
//   —— 这就是「693 增伤乱穿犀牛」（检测早于增伤）。
// DETECT 类别 → 吃 `damage_suppress_mask`（"挡伤失效"也该废掉受高伤检测）。
void BattleContext::install_default_damage_guard_detect() {
    for (int owner = 0; owner < 2; ++owner) {
        register_default_damage_effect(
            DamagePhase::GUARD_DETECT,
            owner,
            DamageEffectCategory::DETECT,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                const DamageSnapshot& damage = ctx->resolvedDamage;
                const int defender = damage.defenderId;
                if (defender < 0 || defender > 1 || bucket_owner != defender) {
                    return;   // 只记"我是本次攻击的防守方"的那一趟
                }
                const bool red = damage.isRed && damage.final > 0;
                ctx->ws.guard_detect_damage[defender] = red ? damage.final : 0;
                ctx->ws.guard_detect_happened[defender] = red;
            }, BattleCallbackCopy::Audited);
    }
}

// 非通用增伤（乘法通道）——官方 L352：「通用增伤……**所有的通用增伤加法计算，
// 而非通用增伤全部乘法计算**」。措辞判据是"**额外**提升X%"（如 693 圣光吟诵）。
// 单独一个阶段（AMP_EXTRA）且排在通用增伤（AMP）之后——这正是"693 增伤乱穿犀牛"的结构：
// 犀牛的受高伤检测在链首（GUARD_DETECT），之后才被 693 抬起来的伤害它看不到。
// AMP 类别 → **不被** damage_suppress_mask 抑制（增伤不是"挡伤"）。
void BattleContext::install_default_damage_amp_extra() {
    for (int owner = 0; owner < 2; ++owner) {
        register_default_damage_effect(
            DamagePhase::AMP_EXTRA,
            owner,
            DamageEffectCategory::AMP,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                DamageSnapshot& damage = ctx->resolvedDamage;
                if (damage.attackerId < 0 || damage.attackerId > 1
                    || bucket_owner != damage.attackerId) {
                    return;
                }
                if (damage.final <= 0) {
                    return;
                }
                for (int i = 0; i < 4; ++i) {
                    const int v = ctx->damage_add_extra_mul[bucket_owner][i];
                    if (v == 0) {
                        continue;
                    }
                    damage.final = checked_pct_mul(damage.final, v, "battleContext 通用增伤乘区");
                }
                if (damage.final < 0) {
                    damage.final = 0;
                }
            }, BattleCallbackCopy::Audited);
    }
}

// ── 异常状态自带的伤害/回复修正（2026-09-18）────────────────────────────────
//
// 官方 effect_des kind=2 的逐条文本驱动。**全部用"常驻管线条目 + 回调里实时查异常"**：
// 异常状态**不是回合类效果** —— `abnormal_status_end_round` 在 context、不参与断回合、
// 也没有"每回合重写"的注册点，所以**绝不能**写 `ws.damage_add_pct` 那类回合槽
// （ws 每回合 `memset` 清 0 → 会退化成"只在施加那回合生效"的静默失败，
//   见 battleWorkspace.h 的字段表）。放在这里的条目是 TEAM 绑定的，换宠不作废。
//
// 阶段归属判据（与 693/犀牛那套同源，官方 L352）：
//   · 原文**没有**"额外"二字 → 通用通道（增伤 AMP / 减伤 REDUCE_PCT）
//   · 原文**有**"额外"二字   → 非通用（乘法）通道 AMP_EXTRA
//
// 清单（原文见 abnormal-types.h 或数据库 effect_des.kind=2）：
//   14 狂暴    「造成的攻击伤害翻倍」              → AMP 攻击方 +100
//   33 星赐    「造成的攻击伤害提升30%」            → AMP 攻击方 +30
//   26 虚弱诅咒「造成的攻击伤害额外降低50%」        → AMP_EXTRA 攻击方 -50
//   25 致命诅咒「受到的攻击伤害额外提升50%」        → AMP_EXTRA 承受方 +50
//   11 衰弱    「按衰弱回合数受到攻击伤害额外提升 25/50/100/250/500%」→ AMP_EXTRA 承受方
//   12 山神守护「每回合**对手**受到的攻击伤害减少80%」→ REDUCE_PCT 承受方（查对面）
//   34 星哲    「造成的**固定伤害、百分比伤害**提升30%」→ 粉伤 AMP
void BattleContext::install_default_abnormal_mods() {
    for (int owner = 0; owner < 2; ++owner) {
        // ① AMP·攻击方：狂暴（翻倍）/ 星赐（+30%）
        register_default_damage_effect(
            DamagePhase::AMP, owner, DamageEffectCategory::AMP,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                DamageSnapshot& d = ctx->resolvedDamage;
                if (d.attackerId < 0 || d.attackerId > 1 || bucket_owner != d.attackerId
                    || d.final <= 0) {
                    return;
                }
                int pct = 0;
                if (ctx->has_active_abnormal_status(bucket_owner,
                        static_cast<int>(AbnormalStatusId::Berserk))) {
                    pct += 100;
                }
                if (ctx->has_active_abnormal_status(bucket_owner,
                        static_cast<int>(AbnormalStatusId::StarBlessing))) {
                    pct += 30;
                }
                if (pct == 0) {
                    return;   // 无异常 → 零行为（不碰 ws.damage_add_pct 那条既有通道）
                }
                d.addPct += pct;
                d.final = checked_pct_mul(d.final, pct, "battleContext 异常增伤");
            }, BattleCallbackCopy::Audited);

        // ② AMP_EXTRA·攻击方：虚弱诅咒（造成的攻击伤害额外降低50%）
        register_default_damage_effect(
            DamagePhase::AMP_EXTRA, owner, DamageEffectCategory::AMP,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                DamageSnapshot& d = ctx->resolvedDamage;
                if (d.attackerId < 0 || d.attackerId > 1 || bucket_owner != d.attackerId
                    || d.final <= 0) {
                    return;
                }
                if (ctx->has_active_abnormal_status(bucket_owner,
                        static_cast<int>(AbnormalStatusId::WeaknessCurse))) {
                    d.final = d.final * 50 / 100;
                }
            }, BattleCallbackCopy::Audited);

        // ③ AMP_EXTRA·承受方：致命诅咒（受到攻击伤害额外 +50%）/ 衰弱（按回合数 +25%~500%）
        register_default_damage_effect(
            DamagePhase::AMP_EXTRA, owner, DamageEffectCategory::AMP,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                DamageSnapshot& d = ctx->resolvedDamage;
                if (d.defenderId < 0 || d.defenderId > 1 || bucket_owner != d.defenderId
                    || !d.isRed || d.final <= 0) {
                    return;
                }
                if (ctx->has_active_abnormal_status(bucket_owner,
                        static_cast<int>(AbnormalStatusId::DeathCurse))) {
                    d.final = d.final * 150 / 100;   // 额外 +50%
                }
                const int weakness = static_cast<int>(AbnormalStatusId::Weakness);
                if (ctx->has_active_abnormal_status(bucket_owner, weakness)) {
                    // 官方 11：「若衰弱的**回合数**为 1/2/3/4/5 及以上，则受到的攻击伤害
                    // 额外提升 25%/50%/100%/250%/500%」。语料 idx=119「**衰弱层数取决于衰弱回合数**」
                    // → 层数 = 异常图标上显示的剩余回合数（`end - roundCount`，clamp 1..5）。
                    // ⚠️ 口径**待实测**：另一种读法是"施加以来的第几个回合"，两者在长时长衰弱上不同。
                    const int remaining = ctx->get_abnormal_status_end_round(bucket_owner, weakness)
                                        - ctx->roundCount;
                    static constexpr int kWeaknessPct[5] = {25, 50, 100, 250, 500};
                    int idx = remaining < 1 ? 0 : (remaining > 5 ? 4 : remaining - 1);
                    d.final = checked_pct_mul(d.final, kWeaknessPct[idx], "battleContext 虚弱增幅");
                }
            }, BattleCallbackCopy::Audited);

        // ④ REDUCE_PCT·承受方：山神守护（"每回合**对手**受到的攻击伤害减少80%"）
        //    ⚠️ 判定方是**对面**：山神守护挂在 A 身上时，减伤落在 B 的受击上。
        //    减伤区 → MITIGATE 类别（可被"挡伤失效"抑制），与其它减伤先后见本阶段注册序。
        register_default_damage_effect(
            DamagePhase::REDUCE_PCT, owner, DamageEffectCategory::MITIGATE,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                DamageSnapshot& d = ctx->resolvedDamage;
                if (d.defenderId < 0 || d.defenderId > 1 || bucket_owner != d.defenderId
                    || !d.isRed || d.final <= 0) {
                    return;
                }
                if (ctx->has_active_abnormal_status(1 - bucket_owner,
                        static_cast<int>(AbnormalStatusId::MountainGuardian))) {
                    d.final = d.final * 20 / 100;   // 减少 80%
                }
            }, BattleCallbackCopy::Audited);

        // ⑤ 粉伤 AMP·来源方：星哲（造成的固定伤害、百分比伤害提升30%）
        //    粉伤管线每阶段按 {actor, target} 各走一趟 → 用 resolvedPink.actor 自守。
        //    真伤不走粉伤管线（deal_damage 只把 FIXED/PERCENT/PERCENT_VALUE 分流进去）
        //    → 天然只作用于固定/百分比，与官方文本一致。
        register_default_pink_effect(
            PinkDamagePhase::AMP, owner,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                PinkDamageResolved& r = ctx->resolvedPink;
                if (r.actor < 0 || r.actor > 1 || bucket_owner != r.actor || r.final <= 0) {
                    return;
                }
                if (ctx->has_active_abnormal_status(r.actor,
                        static_cast<int>(AbnormalStatusId::StarWisdom))) {
                    r.final = r.final * 130 / 100;
                }
            }, BattleCallbackCopy::Audited);

        // ⑥ FLOOR·承受方：沸涌 36（官方 effect_des 304「受到的攻击伤害至少为其最大体力的
        //    30%，对手打出致命一击时效果提升至50%」；2026-09-20 烧伤三精灵线入编，燔薪照日
        //    effect 1676 施加）。红伤规则、与 FLOOR 阶段既有的 447 保底同相位——取 max 语义
        //    （两个保底并存时抬到更高者）；AMP 类别 → 不被挡伤失效掩码抑制。
        register_default_damage_effect(
            DamagePhase::FLOOR, owner, DamageEffectCategory::AMP,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                DamageSnapshot& d = ctx->resolvedDamage;
                if (d.defenderId < 0 || d.defenderId > 1 || bucket_owner != d.defenderId
                    || !d.isRed || d.final < 0) {
                    return;
                }
                if (!ctx->has_active_abnormal_status(bucket_owner,
                        static_cast<int>(AbnormalStatusId::Boil))) {
                    return;
                }
                const int max_hp = ctx->seerRobot[bucket_owner]
                                       .elfPets[ctx->on_stage[bucket_owner]]
                                       .numericalBase[NumericalPropertyIndex::HP];
                const int floor_pct = d.isCrit ? 50 : 30;
                const int floor_value = max_hp * floor_pct / 100;
                if (d.final < floor_value) {
                    d.final = floor_value;
                }
            }, BattleCallbackCopy::Audited);
    }
}

// 保底伤害（FLOOR 阶段）——"造成的伤害不少于{0}"（effect 447 族，133 个技能在用）。
// 官方时点链（L345）：「犀牛魂印—通用增伤—693增伤—**保底伤害**—护盾」：保底在
// GUARD_DETECT/AMP/减伤区之后、锁伤（CAP）之前 → 前面被减下去的伤由它抬回 {0}，
// 也穿不过它之后的挡伤/免伤（BLOCK 在 FLOOR 后，照样能归零）。
// 数值来源 `ws.damage_floor[attackerId]`：攻击技能的效果体在 SKILL_EFFECT（管线之前）写入。
// AMP 类别 → 不被 damage_suppress_mask 抑制（保底是数值修正不是"挡伤"）。
void BattleContext::install_default_damage_floor() {
    for (int owner = 0; owner < 2; ++owner) {
        register_default_damage_effect(
            DamagePhase::FLOOR,
            owner,
            DamageEffectCategory::AMP,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                DamageSnapshot& damage = ctx->resolvedDamage;
                if (damage.attackerId < 0 || damage.attackerId > 1
                    || bucket_owner != damage.attackerId) {
                    return;   // 只处理"我是本次攻击的攻方"的那一趟
                }
                if (!damage.isRed || damage.final < 0) {
                    return;   // 保底是红伤规则；负值留给后续阶段钳
                }
                const int floor_value = ctx->ws.damage_floor[damage.attackerId];
                if (floor_value > 0 && damage.final < floor_value) {
                    damage.final = floor_value;
                }
            }, BattleCallbackCopy::Audited);
    }
}

void BattleContext::install_default_damage_block() {
    for (int owner = 0; owner < 2; ++owner) {
        // 挡伤归零只对"防御方"生效。管线在 BLOCK 阶段先后走攻击方/防御方两个桶，
        // 因此回调里用 resolvedDamage.defenderId 判断当前桶 owner 是否为防御方。
        // BLOCK 类别 → 可被 damage_suppress_mask 抑制（蚀砚之泪≥4滴"挡伤失效"）。
        register_default_damage_effect(
            DamagePhase::BLOCK,
            owner,
            DamageEffectCategory::BLOCK,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                DamageSnapshot& damage = ctx->resolvedDamage;
                const int defender = damage.defenderId;
                if (defender < 0 || defender > 1 || bucket_owner != defender) {
                    return;
                }
                if (!damage.isRed || damage.final <= 0) {
                    return;  // 只挡红伤（技能攻击伤害），已被挡下的不重复处理
                }
                if (damage.skip_routine_block) {
                    // 属性伤害不吃**常规**挡伤（用户 2026-09-18 口径，见 DamageSnapshot 注释）：
                    // "免疫下N次攻击伤害"票不响应它；但**系别条件性**抵挡（如岚"免疫非本系技能
                    // 伤害"）是插件自己注册的 BLOCK 条目，不看本标志、按 attribute_element 自行判。
                    return;
                }
                // 次数型免伤（"免疫下N次攻击伤害"）：纯查询命中才消费——非次数型（窗口/永久）
                // 命中也不扣，故两个调用都要走。
                if (!ctx->is_immune(defender, ImmunityType::DAMAGE, ctx->currentState)) {
                    return;
                }
                ctx->consume_immune(defender, ImmunityType::DAMAGE, ctx->currentState);
                // 伤害类免疫成功事件（T5b 2026-10-21，红伤侧）：amount = 挡下前 final。
                {
                    BattleEvent ev{EventType::EVENT_DAMAGE_IMMUNED, damage.attackerId,
                                   defender, damage.final,
                                   static_cast<int>(ctx->currentState)};
                    ev.damage_kind = static_cast<int>(DamageKind::NORMAL);
                    ctx->event_center_.emit(ev);
                }
                // 完全挡下：整段快照归零（不只 final——下游若读 base 不应看到幻影伤害）。
                damage.base = 0;
                damage.afterAdd = 0;
                damage.afterMul = 0;
                damage.final = 0;
                damage.addPct = 0;
                damage.mulCoef = 0.0;
            }, BattleCallbackCopy::Audited);
    }
}

void BattleContext::install_default_damage_amp() {
    for (int owner = 0; owner < 2; ++owner) {
        // 增伤只从"攻击方"的槽位读取。管线在 AMP 阶段会先后走攻击方/防御方两个桶，
        // 因此回调里用 resolvedDamage.attackerId 判断当前桶 owner 是否为攻击方。
        // AMP 类别 → **不被** damage_suppress_mask 抑制（官方口径：增伤/减伤都不是"挡伤"，
        // "使对手挡伤失效"只废归零类，见 DamageEffectCategory）。
        register_default_damage_effect(
            DamagePhase::AMP,
            owner,
            DamageEffectCategory::AMP,
            [](BattleContext* ctx, int bucket_owner) {
                if (!ctx) {
                    return;
                }
                DamageSnapshot& damage = ctx->resolvedDamage;
                if (damage.attackerId < 0 || damage.attackerId > 1
                    || bucket_owner != damage.attackerId) {
                    return;
                }
                if (damage.final <= 0) {
                    return;
                }
                const int pct = ctx->ws.damage_add_pct[bucket_owner];
                const int flat = ctx->ws.damage_add_flat[bucket_owner];
                if (pct == 0 && flat == 0) {
                    return;
                }
                damage.addPct += pct;   // 记进快照，供调试/下游读取
                damage.final = checked_pct_mul(damage.final, pct, "battleContext 增伤乘加平顶") + flat;
                if (damage.final < 0) {
                    damage.final = 0;
                }
            }, BattleCallbackCopy::Audited);
    }
}

bool BattleContext::need_input() const {
    return at_input_state() && !input_pending();
}

bool BattleContext::at_input_state() const {
    switch (currentState) {
        case State::CHOOSE_AFTER_DEATH:
        // 判据统一为 hp <= 0（与 BATTLE_AFTER_DEFEATED / needDeathSwitch JSON 同口径；
        // 原先 == 0 漏掉负体力——死后选择入场判 hp<=0、这里判 hp==0 会两头不一致）。
        // 若两边场上都活着（死亡被奶活/复活逆转），这里返回 false、
        // handle_ChooseAfterDeath 的活锁守卫负责推进状态——两处判据必须一致。
        if (seerRobot[0].elfPets[on_stage[0]].hp() <= 0
            || seerRobot[1].elfPets[on_stage[1]].hp() <= 0
        ) return true;
        else return false;
        case State::OPERATION_CHOOSE_SKILL_MEDICAMENT:
            return true;
        default:
            return false;
    }
}

// ── 输入缓冲（FIFO）：多线程下的访问口，全部持 input_mutex（锁序见成员处）────────
// 队首弹出用 erase：缓冲区里只有个位数的包，搬移代价可以忽略，换来"顺序 = 写入顺序"。

void BattleContext::push_input(const int packet[4]) {
    push_input(reinterpret_cast<const char*>(packet));
}

void BattleContext::push_input(const char* bytes) {
    std::lock_guard<std::mutex> lk(input_mutex);
    if (is_empty) {
        m_buffer.clear();  // 空闲期的预留/残留字节不算输入，队列从干净处起头
    }
    m_buffer.insert(m_buffer.end(), bytes, bytes + kInputPacketBytes);
    is_empty = false;
}

bool BattleContext::input_pending() const {
    std::lock_guard<std::mutex> lk(input_mutex);
    return !is_empty;
}

bool BattleContext::pop_input(int out[4]) {
    std::lock_guard<std::mutex> lk(input_mutex);
    if (is_empty || m_buffer.size() < kInputPacketBytes) {
        // 不足一个整包 = 坏数据：丢弃，免得同一个残包被反复解析。
        m_buffer.clear();
        is_empty = true;
        return false;
    }
    std::memcpy(out, m_buffer.data(), kInputPacketBytes);
    m_buffer.erase(m_buffer.begin(), m_buffer.begin() + static_cast<std::ptrdiff_t>(kInputPacketBytes));
    is_empty = m_buffer.empty();
    return true;
}

void BattleContext::clear_input() {
    std::lock_guard<std::mutex> lk(input_mutex);
    m_buffer.clear();
    is_empty = true;
}

std::size_t BattleContext::queued_input_packets() const {
    std::lock_guard<std::mutex> lk(input_mutex);
    return is_empty ? 0 : m_buffer.size() / kInputPacketBytes;
}

void BattleContext::generateState() {
    this->failed_attempts = 0;
    if (currentState == State::FINISHED) {
        return;
    }

    const std::size_t index = find_state_index(currentState);
    if (index >= kLinearStateOrder.size()) {
        currentState = State::FINISHED;
        return;
    }

    if (index + 1 >= kLinearStateOrder.size()) {
        currentState = State::BATTLE_ROUND_COMPLETION;
        return;
    }

    currentState = kLinearStateOrder[index + 1];
}

// 终局（D5 结束标志位模型）：立旗 + 跳 FINISHED + 单次回调。
// 各检查点（漏斗完成评估 / ROUND_START 回合上限 / 死切入口）都收敛到这里；
// 可重入 —— 旗已立时只保证 FINISHED 与回调幂等，不重复通知。
void BattleContext::finish_battle() {
    const bool first_time = !finish_flag;
    finish_flag = true;
    if (first_time) {
        // 结算快照（D5）：立旗瞬间的存活数定档——晚到的亡语复活不翻盘
        //（官方口径"己方压轴击杀对手压轴重生也算自己赢"）。
        for (int side = 0; side < 2; ++side) {
            int alive = 0;
            for (int i = 0; i < 6; ++i) {
                if (seerRobot[side].elfPets[i].hp() > 0) {
                    ++alive;
                }
            }
            finish_alive_snapshot[side] = alive;
        }
    }
    currentState = State::FINISHED;
    if (first_time && on_finish) {
        on_finish(*this);
    }
}

int BattleContext::settlement_alive_count(int side) const {
    if (side < 0 || side > 1) {
        return 0;
    }
    int alive;
    if (finish_alive_snapshot[side] >= 0) {
        alive = finish_alive_snapshot[side];
    } else {
        alive = 0;
        for (int i = 0; i < 6; ++i) {
            if (seerRobot[side].elfPets[i].hp() > 0) {
                ++alive;
            }
        }
    }
    // "视为存活"加账（薇尔诗黄金万象，effect_des 523）：快照口径下已死、
    // 但结算视为存活的槽——在汇报时点读取（晚于立旗，亡语侧的置位赶得上）。
    for (int i = 0; i < 6; ++i) {
        if (settlement_treated_alive[side][i] && seerRobot[side].elfPets[i].hp() <= 0) {
            ++alive;
        }
    }
    return alive;
}

void BattleContext::back_to_last_state() {
    ++failed_attempts;
    if (MAX_ATTEMPTS && failed_attempts > MAX_ATTEMPTS) {
        currentState = State::FINISHED;
        return;
    }

    if (currentState == State::FINISHED) {
        currentState = State::BATTLE_ROUND_COMPLETION;
        return;
    }

    const std::size_t index = find_state_index(currentState);
    if (index == 0 || index >= kLinearStateOrder.size()) {
        currentState = State::GAME_START;
        return;
    }

    currentState = kLinearStateOrder[index - 1];
}

void BattleContext::registerEffect(State trigger, int owner, std::unique_ptr<ContinuousEffect> effect,
                                   EffectContainer container) {
    // valid_id 绑定 / 同源去重 / 回合计数回滚都在 TimedBucket::register_effect 内完成。
    bucket_for(this, container).register_effect(trigger, owner, std::move(effect),
                                                round_effect_valid_id[owner]);
}

void BattleContext::registerEffect(State trigger, int owner, ContinuousEffect&& effect,
                                   EffectContainer container) {
    bucket_for(this, container).register_effect(trigger, owner, std::move(effect),
                                                round_effect_valid_id[owner]);
}

bool BattleContext::dispatch_lethal_damage(const LethalDamageNotice& hit) {
    if (hit.side < 0 || hit.side > 1 || hit.slot < 0 || hit.slot >= 6) return true;
    const int side = hit.side;
    auto& dispatch = lethal_damage_dispatch_[side];
    const auto still_lethal = [&] {
        return on_stage[side] == hit.slot && watcher_valid_id[side] == hit.stage_epoch
            && roundCount == hit.round && currentState == hit.state
            && seerRobot[side].elfPets[hit.slot].hp() == 0 && !is_death_registered(side, hit.slot)
            && !is_vanished(side, hit.slot);
    };
    if (!still_lethal()) return true;
    if (dispatch.active) {
        dispatch.superseded = true;
        return true;
    }
    if (lethal_damage_hooks_[side].empty()) return true;

    // 同侧不递归；允许插入伤害触发对侧（最多两层）。回调可换宠/改登记，遍历快照。
    const auto hooks = lethal_damage_hooks_[side];
    struct DispatchGuard {
        bool& active;
        ~DispatchGuard() { active = false; }
    } guard{dispatch.active};
    dispatch = {true, false};
    for (const auto& binding : hooks) {
        if (dispatch.superseded || !still_lethal()) break;
        if (binding.slot == hit.slot && binding.stage_epoch == hit.stage_epoch) {
            binding.fn(this, hit);
        }
    }
    // 保命已完成、已经裁定死亡或目标变化，都不能再发本笔预死亡通知。
    return !dispatch.superseded && still_lethal();
}

void BattleContext::clear_on_stage_abnormal_statuses(int robotId) {
    if (robotId < 0 || robotId > 1) {
        return;
    }
    abnormal_status_end_round[robotId].fill(0);
}

void BattleContext::clear_all_on_stage_abnormal_statuses() {
    clear_on_stage_abnormal_statuses(0);
    clear_on_stage_abnormal_statuses(1);
}

void BattleContext::cleanup_expired_effects() {
    // 清理每个时点桶中：
    //   1. 自然过期的效果（isExpired）
    //   2. 被断回合/切换作废的效果（valid_id 不匹配）
    // 同时扣减各自的回合计数。判定谓词只在 TimedBucket::cleanup 内写一次。
    skills_effects.cleanup(roundCount, round_effect_valid_id);
    soul_mark_effects.cleanup(roundCount, round_effect_valid_id);
    death_cleanup_effects.cleanup(roundCount, round_effect_valid_id);
    suit_effects.cleanup(roundCount, round_effect_valid_id);   // 套装 TEAM 条目不随回合过期，清理只走惰性移除
    passive_effects.cleanup(roundCount, round_effect_valid_id);

    // 清理过期的断回合补偿 watcher（事件中心统一管理生命周期）
    // 传 watcher_valid_id 供 cleanup 检查 ON_STAGE 监听器是否被切换作废
    event_center_.cleanup(roundCount, watcher_valid_id);

    // 清理窗口已过的免疫 Provider
    rule_center_.cleanup(roundCount);
}

// invalidate_all_round_effects 已内联至头文件（插件需可见）。

int BattleContext::register_break_callback(int owner, int duration_rounds,
                                           std::function<void(BattleContext*)> fn) {
    if (owner < 0 || owner > 1) return -1;
    // ON_STAGE 监听器：绑定当前 watcher_valid_id[owner]，切换精灵时作废（补偿不继承给新精灵）
    return event_center_.register_watcher(
        EventType::EVENT_BREAK,
        owner,
        roundCount,        // register_round
        duration_rounds,   // 0 = 永久
        /*once=*/true,     // 被断补偿只触发一次，触发后自动移除
        [fn = std::move(fn), owner](BattleContext* ctx, const BattleEvent& event) {
            if (event.target != owner) {
                return;  // 只有自己被断才触发
            }
            fn(ctx);
        },
        WatcherScope::ON_STAGE,
        watcher_valid_id[owner]);
}

void BattleContext::remove_break_callback(int owner, int callback_id) {
    (void)owner;  // 兼容层：watcher 自含 owner，注销只需 id
    event_center_.remove_watcher(callback_id);
}


void BattleContext::set_abnormal_status_end_round(int robotId, int statusId, int endRound) {
    if (robotId < 0 || robotId > 1 || !is_valid_abnormal_status_id(statusId)) {
        return;
    }
    abnormal_status_end_round[robotId][statusId] = endRound;
}

void BattleContext::apply_abnormal_status_for_rounds(int robotId, int statusId, int durationRounds) {
    if (durationRounds <= 0) {
        return;
    }
    set_abnormal_status_end_round(robotId, statusId, roundCount + durationRounds);
}

int BattleContext::get_abnormal_status_end_round(int robotId, int statusId) const {
    if (robotId < 0 || robotId > 1 || !is_valid_abnormal_status_id(statusId)) {
        return 0;
    }
    return abnormal_status_end_round[robotId][statusId];
}

bool BattleContext::has_active_abnormal_status(int robotId, int statusId) const {
    if (robotId < 0 || robotId > 1 || !is_valid_abnormal_status_id(statusId)) {
        return false;
    }
    return roundCount < abnormal_status_end_round[robotId][statusId];
}

bool battle_rules::is_active_switch_blocked(const BattleContext& ctx, int side) {
    if (side < 0 || side > 1) {
        return false;
    }
    // 只查实际禁止主动切换的异常（凝滞、瘫痪），不是整个限制类异常集合。
    for (int id = 0; id <= kOfficialAbnormalStatusMaxId; ++id) {
        if (abnormal_status_blocks_active_switch(static_cast<AbnormalStatusId>(id)) &&
            ctx.has_active_abnormal_status(side, id)) {
            return true;
        }
    }
    // 回合类锁切票是独立来源，例如莫塔里安第五技能。
    return ctx.rule_center_.is_switch_locked(side, ctx.roundCount);
}

// 「被击败效果失效」覆盖的死亡时点桶（百罗鬼帝 2085，2026-09-22）。
// 只收"倒下方自己的被击败效果"两个桶：DEFEAT_STATUS = 新版"未被击败/被击败时"、
// AFTER_DEFEATED = "被击败后"。击败方的两个桶（OPPONENT_DEFEAT_STATUS /
// AFTER_DEFEATING_OPPONENT）是击杀者的击败类效果，不在压制面；免死拦截器层也
// 不在（见 battleContext.h 字段注释）。
// 引擎内部保留 source 段（插件 source_id 均为正的技能/魂印 id）：印记结算节点的
// 同源去重键。999900001 远超现网 id 段。
static constexpr int kHpConsumeMarkSourceId = 999900001;

// 印记结算节点（被动桶，挂印者侧 13/23 各一个）：转发逐印记结算。
static EffectResult hp_consume_mark_settle_node(BattleContext* ctx, const EffectArgs& args) {
    if (ctx && args.int_count >= 1) {
        ctx->settle_hp_consume_marks(args.int_args[0]);
    }
    return EffectResult::kOk;
}

static bool is_defeated_timing_state(State state) {
    return state == State::BATTLE_DEFEAT_STATUS
        || state == State::BATTLE_AFTER_DEFEATED;
}

void BattleContext::register_death_cleanup_effect(State trigger, int owner,
                                                  std::unique_ptr<ContinuousEffect> effect) {
    if (!is_defeated_timing_state(trigger) || owner < 0 || owner > 1) return;
    death_cleanup_effects.register_effect(trigger, owner, std::move(effect), round_effect_valid_id[owner]);
}

// 动作流程时点：这些桶的前提是"该 owner 本回合出了手（选择技能）"。
// 嗑药(USE_MEDICINE)/空操作(NONE)不产生出手，这些时点整条不执行——
//   ① 常规技能的出手前后效果（要求出手才有意义）不触发；
//   ② 受击类效果不归时点桶管（注册在 event 中心，由对方出手派发，不受影响）；
//   ③ 死亡/额外动作时点（15 先手死亡/26 后手死亡/14、24 EXTRA_ACTION）不在此列——
//      斩杀印记等"就算嗑药也触发"的效果以及免死/复活拦截照常走到。
static bool is_action_flow_state(State state) {
    const int id = static_cast<int>(state);
    return (id >= 6 && id <= 13) || (id >= 16 && id <= 23);
}

void BattleContext::execute_registered_actions(int robotId, State state) {
    if (robotId == -1) {
        execute_registered_actions(0, state);
        execute_registered_actions(1, state);
        return;
    }

    // 非出手（嗑药/空操作/无法行动）owner 跳过动作流程时点的魂印/套装/技能桶——
    // 大量技能效果的前提是"出手"。"就算嗑药/空操作也会触发"的效果（死亡印记结算等）
    // 注册进被动桶，不受此守门（时点本身照常走到，只是桶跳过）。
    const bool acted =
        roundChoice[robotId][0] == static_cast<int>(BattleFsm::ActionType::SELECT_SKILL);
    const bool run_action_buckets = acted || !is_action_flow_state(state);

    // 「被击败效果失效」（event_center_.defeat_effects_suppressed，2026-09-22）：
    // 该方被压制时，它的"被击败时/被击败后"桶整体不执行 = 被击败效果无法触发。
    const bool death_timing = is_defeated_timing_state(state);
    const int slot = on_stage[robotId];
    // 场下精灵死亡不压制同侧在场精灵的时点桶。
    const bool registered_death = death_timing && is_death_registered(robotId, slot)
        && seerRobot[robotId].elfPets[slot].hp() <= 0 && !is_vanished(robotId, slot);
    const bool legacy_suppressed = death_timing && event_center_.defeat_effects_suppressed[robotId];
    const bool defeated_suppressed = legacy_suppressed || (registered_death
        && pet_defeat_reactions[robotId][slot] == DefeatReactionPolicy::CleanupOnly);

    if (run_action_buckets && !defeated_suppressed) {
        // 魂印容器 → 套装容器 → 技能容器（官方口径：回合开始"先结算魂印，后结算套装"，
        // "造成伤害前"链套装节点同样在魂印之后；技能侧现状保持不变。见套装线设计文档）。
        soul_mark_effects.execute_at(state, robotId, this);
        suit_effects.execute_at(state, robotId, this);
        skills_effects.execute_at(state, robotId, this);
    }
    // 被动桶：不受动作流程守门；被击败压制同口径生效。
    if (!defeated_suppressed) {
        passive_effects.execute_at(state, robotId, this);
    }
    if (registered_death && !legacy_suppressed) {
        death_cleanup_effects.execute_at(state, robotId, this);
    }
}

//--- 消耗全部体力印记（死亡印记）---

void BattleContext::attach_hp_consume_mark(int marker_side, int marker_slot,
                                           int target_side, int target_slot) {
    if (marker_side < 0 || marker_side > 1 || target_side < 0 || target_side > 1 ||
        marker_slot < 0 || marker_slot >= 6 || target_slot < 0 || target_slot >= 6) {
        return;
    }
    for (const auto& mark : hp_consume_marks) {
        if (mark.marker_side == marker_side && mark.marker_slot == marker_slot &&
            mark.target_side == target_side && mark.target_slot == target_slot) {
            return;  // 幂等：同挂印者-同目标只挂一条
        }
    }
    if (seerRobot[target_side].elfPets[target_slot].hp() <= 0) {
        return;  // 目标已倒：没有可消耗的体力
    }
    hp_consume_marks.push_back(
        {marker_side, marker_slot, target_side, target_slot, /*last_settled_round=*/-1});

    // 结算节点（被动桶）：挂印者侧的先/后手**额外行动时点（14/24）**各注册一个
    // ON_STAGE 常驻节点——嗑药/空操作/被控的跳过路径（ACTION_START 直跳 14/24）与
    // 正常路径都必然经过这里，是"对方行动结束后"的唯一收敛点；逐印记
    // last_settled_round 保证每回合只结一次，无印记时节点空转。
    static constexpr int kSettleEffectId = 1;  // 低 32 位；source 段已隔离
    const EffectArgs args(std::vector<int>{marker_side});
    for (const State st : {State::BATTLE_FIRST_EXTRA_ACTION,
                           State::BATTLE_SECOND_EXTRA_ACTION}) {
        Effect wrapper(kSettleEffectId, 0, marker_side, /*left_round=*/-1, args,
                       &hp_consume_mark_settle_node);
        ContinuousEffect ce(std::move(wrapper), st, marker_side, /*duration=*/-1, roundCount);
        ce.source_id_ = kHpConsumeMarkSourceId;
        // ON_STAGE（用户 2026-09-23 口径"挂印者切走即失效"）：挂印者下场时
        // perform_switch bump epoch 使节点作废；断回合不走此路
        // （invalidate_all_round_effects 对被动桶常驻条目刷 epoch 保命——
        // 印记是非回合类，不吃断回合）。
        ce.scope_ = EffectScope::ON_STAGE;
        passive_effects.register_effect(st, marker_side, std::move(ce),
                                        round_effect_valid_id[marker_side]);
    }
}

void BattleContext::clear_hp_consume_marks(int side, int slot) {
    hp_consume_marks.erase(
        std::remove_if(hp_consume_marks.begin(), hp_consume_marks.end(),
                       [side, slot](const HpConsumeMark& m) {
                           return m.target_side == side && m.target_slot == slot;
                       }),
        hp_consume_marks.end());
}

void BattleContext::clear_hp_consume_marks_attached_by(int side, int slot) {
    hp_consume_marks.erase(
        std::remove_if(hp_consume_marks.begin(), hp_consume_marks.end(),
                       [side, slot](const HpConsumeMark& m) {
                           return m.marker_side == side && m.marker_slot == slot;
                       }),
        hp_consume_marks.end());
}

void BattleContext::settle_hp_consume_marks(int marker_side) {
    if (hp_consume_marks.empty()) {
        return;
    }
    // ⚠️ defeat_pet 内部会因"目标真死"清印记（erase 本向量），迭代必须走快照；
    // last_settled_round 回写到真表的同条记录上。
    const std::vector<HpConsumeMark> snapshot = hp_consume_marks;
    for (const HpConsumeMark& mark : snapshot) {
        if (mark.marker_side != marker_side || mark.last_settled_round == roundCount) {
            continue;  // 14/24 两个结算节点只让先到的生效
        }
        ElfPet& target = seerRobot[mark.target_side].elfPets[mark.target_slot];
        if (target.hp() <= 0) {
            continue;  // 已死：尾部统一解除
        }
        // 消耗全部体力：目标体力直清 0 → 死亡漏斗（免死不可见 / 复活可见，
        // 真二命每回合掉一命——赛学必修15口径）。
        target.hp() = 0;
        defeat_pet(this, mark.target_side, mark.target_slot, marker_side,
                   DefeatCause::HP_CONSUME);
        // INTERCEPTED（复活拉起）→ 印记保留，下回合再算（白龙"斩杀延后"）
        for (auto& m : hp_consume_marks) {
            if (m.marker_side == mark.marker_side && m.marker_slot == mark.marker_slot &&
                m.target_side == mark.target_side && m.target_slot == mark.target_slot) {
                m.last_settled_round = roundCount;
                break;
            }
        }
    }
    // 目标已死（含本次结算致死）→ 印记解除（"直到挂上印记的精灵死亡或切走为止"）
    hp_consume_marks.erase(
        std::remove_if(hp_consume_marks.begin(), hp_consume_marks.end(),
                       [this](const HpConsumeMark& m) {
                           return seerRobot[m.target_side].elfPets[m.target_slot].hp() <= 0;
                       }),
        hp_consume_marks.end());
}

std::string BattleContext::getStateJson() const {
    // ... (existing implementation kept below)
    auto append_skills = [](std::ostringstream& oss, const ElfPet& pet) {
        oss << "\"skills\":[";
        for (int i = 0; i < 5; ++i) {
            const auto& skill = pet.skills[i];
            oss << "{\"id\":" << skill.id
                << ",\"name\":\"" << skill.name
                << "\",\"pp\":" << skill.pp
                << ",\"maxPp\":" << skill.maxPP
                << "}";
            if (i < 4) {
                oss << ",";
            }
        }
        oss << "]";
    };

    // 玩家级异常状态（异常挂在 robot 上，不跟单只宠物走）：id + 中文名 + 剩余回合。
    // 快照（INPUT_REQUIRED/SYNC_STATE 内嵌）就带上，前端不必再追问 fullstate。
    auto json_escape = [](const std::string& s) -> std::string {
        std::string out;
        for (char c : s) {
            if (c == '"' || c == '\\') {
                out += '\\';
            }
            out += c;
        }
        return out;
    };
    auto append_abnormals = [this, &json_escape](std::ostringstream& oss, int robot_id) {
        oss << "\"abnormalStates\":[";
        bool first = true;
        for (int ab_id = 0; ab_id <= kOfficialAbnormalStatusMaxId; ++ab_id) {
            if (abnormal_status_end_round[robot_id][ab_id] <= roundCount) {
                continue;
            }
            if (!first) {
                oss << ",";
            }
            first = false;
            oss << "{\"id\":" << ab_id
                << ",\"name\":\"" << json_escape(abnormal_status_name_cn(ab_id))
                << "\",\"remaining\":" << (abnormal_status_end_round[robot_id][ab_id] - roundCount)
                << "}";
        }
        oss << "]";
    };

    // ── 效果显示 G3（规范 docs/07-工具与测试/效果显示gate规范.md §3/§4）──────────
    // 快照是"立刻可渲染"出口：驻留显示态在此给出渲染就绪的摘要（§1.1 只锁驻留态）。
    // 场上宠印记：形状与 fullstate marks 一致（id+name+count；name 是过渡字段，
    // Mark id→描述固定表随 G4 display 段落地后退役，见规范债务 #4）。
    auto append_onstage_marks = [this, &json_escape](std::ostringstream& oss, int robot_id) {
        oss << "\"marks\":[";
        const int slot = on_stage[robot_id];
        bool first = true;
        if (slot >= 0 && slot < 6) {
            for (const Mark& m : seerRobot[robot_id].elfPets[slot].marks) {
                if (!first) {
                    oss << ",";
                }
                first = false;
                oss << "{\"id\":" << m.id
                    << ",\"name\":\"" << json_escape(m.name)
                    << "\",\"count\":" << m.count << "}";
            }
        }
        oss << "]";
    };
    // 效果摘要：回合类桶条目（四桶，duration>0）+ RuleCenter 活票，按 robot 分组。
    // 过滤（规范 §4 G4 枚举器口径）：expired / ON_STAGE epoch 不符（已断回合/切出作废，
    // 等 cleanup 移除）/ actionOneShot（一次性在途节点，无显示义务）/ 常驻条目
    // （duration<0：魂印本体已在 soulMark 字段显示，更新器条目是内核机械，均非 buff 面）。
    // C3 口径：桶条目在此**现算** remaining（渲染面）；fullstate 审计出口仍只出原始两维
    // duration/registeredRound——字段名不同（remaining vs duration/registeredRound），
    // 不混口径。按 (effectId, sourceId) 排序保证输出稳定（桶容器是无序 map）。
    auto append_effects_summary = [this](std::ostringstream& oss, int robot_id) {
        struct SummaryEntry {
            int effect_id = 0;
            int source_id = 0;
            int remaining = 0;
            int scope = 0;
            std::vector<int> args;
        };
        std::vector<SummaryEntry> entries;
        const auto collect = [&](const TimedBucket& bucket) {
            for (const auto& [state, per_player] : bucket.all()) {
                (void)state;
                for (const auto& [key, eff] : per_player[robot_id]) {
                    (void)key;
                    if (!eff.isRoundEffect() || eff.isActionOneShot()
                        || eff.isExpired(roundCount)) {
                        continue;
                    }
                    if (eff.scope_ == EffectScope::ON_STAGE
                        && eff.valid_id_ != round_effect_valid_id[robot_id]) {
                        continue;
                    }
                    SummaryEntry e;
                    e.effect_id = eff.getEffectId();
                    e.source_id = eff.source_id_;
                    e.remaining = eff.getDurationRounds()
                        - (roundCount - eff.getRegisteredRound());
                    e.scope = eff.scope_ == EffectScope::TEAM ? 1 : 0;
                    if (const Effect* pe = eff.getEffect(); pe && pe->args.int_count > 0) {
                        for (int ai = 0; ai < pe->args.int_count; ++ai) {
                            e.args.push_back(pe->args.int_args[ai]);
                        }
                    }
                    entries.push_back(std::move(e));
                }
            }
        };
        collect(skills_effects);
        collect(soul_mark_effects);
        collect(suit_effects);
        collect(updater_effects);
        std::sort(entries.begin(), entries.end(),
                  [](const SummaryEntry& a, const SummaryEntry& b) {
                      if (a.effect_id != b.effect_id) {
                          return a.effect_id < b.effect_id;
                      }
                      return a.source_id < b.source_id;
                  });
        oss << "\"effects\":{";
        oss << "\"round\":[";
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const SummaryEntry& e = entries[i];
            if (i > 0) {
                oss << ",";
            }
            oss << "{\"effectId\":" << e.effect_id
                << ",\"sourceId\":" << e.source_id
                << ",\"remaining\":" << e.remaining
                << ",\"scope\":" << e.scope;
            if (!e.args.empty()) {
                oss << ",\"args\":[";
                for (std::size_t ai = 0; ai < e.args.size(); ++ai) {
                    if (ai > 0) {
                        oss << ",";
                    }
                    oss << e.args[ai];
                }
                oss << "]";
            }
            oss << "}";
        }
        oss << "],\"tickets\":[";
        bool first_ticket = true;
        for (const RuleTicket& t : rule_center_.entries()) {
            if (t.source_owner != robot_id || rule_center_.is_expired(t, roundCount)) {
                continue;
            }
            if (!first_ticket) {
                oss << ",";
            }
            first_ticket = false;
            oss << "{\"sourceEffectId\":" << t.source_effect_id
                << ",\"category\":" << static_cast<int>(t.category)
                << ",\"counts\":" << t.remaining_counts
                << ",\"rounds\":" << t.remaining_rounds;
            if (t.category == RuleCategory::HEAL_MOD_PCT) {
                oss << ",\"healModPct\":" << t.heal_mod_pct;
            }
            oss << "}";
        }
        oss << "],\"watchers\":[";
        // 事件 watcher 窗口（G3 新收编的驻留显示态，2026-11-23 考古发现）：
        // j5_arm 族的"N 回合窗口"不住时点桶也不住 RuleCenter，住 event_center_ 的
        // watcher 表——摘要第三来源。活跃口径与投递侧一致：duration>0 且
        // roundCount < register_round+duration（0=永久窗口，remaining 出 -1，
        // 与桶条目"负=永久"渲染口径统一）；ON_STAGE scope 且 epoch 不符 = 已被
        // 切换作废，跳过。回调 fn 不可序列化（C1：只出窗口维度）。
        struct WatcherEntry {
            int event = 0;
            int start = 0;
            int rounds = 0;
            int remaining = 0;
            bool once = false;
            int scope = 0;
            int source_effect_id = 0;   // G4 债务 #8：登记效果归属（0 = 未归属）
        };
        std::vector<WatcherEntry> wentries;
        for (const auto& [id, w] : event_center_.watchers()) {
            (void)id;
            if (w.owner != robot_id) {
                continue;
            }
            const bool permanent = w.duration_rounds == 0;
            if (!permanent && roundCount >= w.register_round + w.duration_rounds) {
                continue;
            }
            if (w.scope_ == WatcherScope::ON_STAGE
                && w.valid_id_ != watcher_valid_id[robot_id]) {
                continue;
            }
            WatcherEntry e;
            e.event = static_cast<int>(w.type);
            e.start = w.register_round;
            e.rounds = w.duration_rounds;
            e.remaining = permanent ? -1 : (w.register_round + w.duration_rounds - roundCount);
            e.once = w.once;
            e.scope = w.scope_ == WatcherScope::TEAM ? 1 : 0;
            e.source_effect_id = w.source_effect_id;
            wentries.push_back(e);
        }
        std::sort(wentries.begin(), wentries.end(),
                  [](const WatcherEntry& a, const WatcherEntry& b) {
                      if (a.event != b.event) {
                          return a.event < b.event;
                      }
                      return a.start < b.start;
                  });
        for (std::size_t i = 0; i < wentries.size(); ++i) {
            const WatcherEntry& w = wentries[i];
            if (i > 0) {
                oss << ",";
            }
            oss << "{\"event\":" << w.event
                << ",\"start\":" << w.start
                << ",\"rounds\":" << w.rounds
                << ",\"remaining\":" << w.remaining
                << ",\"once\":" << (w.once ? "true" : "false")
                << ",\"scope\":" << w.scope
                << ",\"sourceEffectId\":" << w.source_effect_id << "}";
        }
        oss << "]}";    // watchers 数组 + effects 对象收口（player 的 "}" 由调用方出）
    };

    auto append_party = [this, &append_skills](std::ostringstream& oss, int robot_id) {
        oss << "\"party\":[";
        for (int slot = 0; slot < 6; ++slot) {
            const ElfPet& pet = seerRobot[robot_id].elfPets[slot];
            const int max_hp = pet.numericalBase[NumericalPropertyIndex::HP];
            oss << "{"
                << "\"slot\":" << slot << ","
                << "\"id\":" << pet.id << ","
                << "\"name\":\"" << pet.name << "\","
                << "\"hp\":" << pet.hp() << ","
                << "\"maxHp\":" << max_hp << ","
                << "\"alive\":" << (pet.hp() > 0 ? "true" : "false") << ","
                << "\"onStage\":" << (on_stage[robot_id] == slot ? "true" : "false") << ",";
            append_skills(oss, pet);
            oss << "}";
            if (slot < 5) {
                oss << ",";
            }
        }
        oss << "]";
    };

    const bool wait_input_state = currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT
        || currentState == State::CHOOSE_AFTER_DEATH;
    const bool waiting_input = wait_input_state && !input_pending();
    const bool need_death_switch0 = waiting_input && currentState == State::CHOOSE_AFTER_DEATH
        && seerRobot[0].elfPets[on_stage[0]].hp() <= 0;
    const bool need_death_switch1 = waiting_input && currentState == State::CHOOSE_AFTER_DEATH
        && seerRobot[1].elfPets[on_stage[1]].hp() <= 0;

    std::ostringstream oss;
    oss << "{";
    oss << "\"uuid\":" << uuid << ",";
    oss << "\"round\":" << roundCount << ",";
    oss << "\"state\":" << static_cast<int>(currentState) << ",";
    oss << "\"stateName\":\"" << state_name_cn(currentState) << "\",";
    oss << "\"needInput\":" << (waiting_input ? "true" : "false") << ",";
    oss << "\"inputPlayer\":" << current_player_id_ << ",";
    oss << "\"needDeathSwitch\":{";
    oss << "\"player0\":" << (need_death_switch0 ? "true" : "false") << ",";
    oss << "\"player1\":" << (need_death_switch1 ? "true" : "false");
    oss << "},";

    // Player 0 info
    oss << "\"player0\":{";
    oss << "\"onStage\":" << on_stage[0] << ",";
    const ElfPet& pet0 = seerRobot[0].elfPets[on_stage[0]];
    oss << "\"pet\":{";
    oss << "\"id\":" << pet0.id << ",";
    oss << "\"name\":\"" << pet0.name << "\",";
    oss << "\"hp\":" << pet0.hp() << ",";
    oss << "\"maxHp\":" << pet0.numericalBase[NumericalPropertyIndex::HP] << ",";
    oss << "\"levels\":[";
    for (int i = 0; i < kAbilityLevelSlotCount; ++i) {
        oss << ability_levels[0][i];   // 等级本体在 context（不再读 pet）
        if (i + 1 < kAbilityLevelSlotCount) oss << ",";
    }
    oss << "],";
    append_skills(oss, pet0);
    oss << "}";
    oss << ",";
    append_party(oss, 0);
    oss << ",";
    append_abnormals(oss, 0);
    oss << ",";
    append_onstage_marks(oss, 0);
    oss << ",";
    append_effects_summary(oss, 0);
    oss << "},";

    // Player 1 info
    oss << "\"player1\":{";
    oss << "\"onStage\":" << on_stage[1] << ",";
    const ElfPet& pet1 = seerRobot[1].elfPets[on_stage[1]];
    oss << "\"pet\":{";
    oss << "\"id\":" << pet1.id << ",";
    oss << "\"name\":\"" << pet1.name << "\",";
    oss << "\"hp\":" << pet1.hp() << ",";
    oss << "\"maxHp\":" << pet1.numericalBase[NumericalPropertyIndex::HP] << ",";
    oss << "\"levels\":[";
    for (int i = 0; i < kAbilityLevelSlotCount; ++i) {
        oss << ability_levels[1][i];   // 同上
        if (i + 1 < kAbilityLevelSlotCount) oss << ",";
    }
    oss << "],";
    append_skills(oss, pet1);
    oss << "}";
    oss << ",";
    append_party(oss, 1);
    oss << ",";
    append_abnormals(oss, 1);
    oss << ",";
    append_onstage_marks(oss, 1);
    oss << ",";
    append_effects_summary(oss, 1);
    oss << "},";

    // Last actions
    oss << "\"lastActions\":{";
    oss << "\"player0\":{\"type\":" << ws.lastActionType[0] << ",\"index\":" << ws.lastActionIndex[0] << "},";
    oss << "\"player1\":{\"type\":" << ws.lastActionType[1] << ",\"index\":" << ws.lastActionIndex[1] << "}";
    oss << "},";

    // Damage info
    oss << "\"damage\":{";
    oss << "\"pending\":{";
    oss << "\"attacker\":" << ws.pendingDamage.attackerId << ",";
    oss << "\"defender\":" << ws.pendingDamage.defenderId << ",";
    oss << "\"final\":" << ws.pendingDamage.final;
    oss << "},";
    oss << "\"resolved\":{";
    oss << "\"attacker\":" << ws.resolvedDamage.attackerId << ",";
    oss << "\"defender\":" << ws.resolvedDamage.defenderId << ",";
    oss << "\"final\":" << ws.resolvedDamage.final;
    oss << "}";
    oss << "}";

    // ── 效果显示 G4（2026-11-23）：快照 storage 摘要（渲染面）────────────────
    // 只出**已登记** key（STATE_DISPLAY/内核种子），解码就绪立刻可渲染；未登记 key
    // 是审计面的事（fullstate registered:false），不进"立刻可渲染"出口。
    oss << ",\"storage\":{";
    auto append_storage_summary = [&](std::ostringstream& oss,
                                      const FlatStorage& store,
                                      int robot, int slot, const char* container) {
        bool first = true;
        for (const auto& [key, value] : store) {
            const auto* spec = display_reg::DisplayRegistry::instance().find_storage(key);
            if (spec == nullptr) {
                continue;
            }
            if (!first) {
                oss << ",";
            }
            first = false;
            DecodedValue dv;
            const bool ok = spec->decode != nullptr
                ? spec->decode(value, dv)
                : display_reg::DisplayRegistry::decode_generic(*spec, value, dv);
            oss << "{";
            if (robot >= 0) {
                oss << "\"robot\":" << robot << ",\"slot\":" << slot << ",";
            }
            oss << "\"key\":" << key
                << ",\"container\":\"" << container << "\""
                << ",\"name\":\"" << json_escape(spec->name_zh) << "\""
                << ",\"kind\":\"" << spec->kind << "\""
                << ",\"value\":\"" << (ok ? dv.text : "?") << "\"}";
        }
    };
    std::ostringstream battle_probe;
    append_storage_summary(battle_probe, plugin_storage, -1, -1, "battle");
    std::ostringstream pets_probe;
    for (int r = 0; r < 2; ++r) {
        for (int sl = 0; sl < 6; ++sl) {
            const ElfPet& pet = seerRobot[r].elfPets[sl];
            append_storage_summary(pets_probe, pet.soulmark_storage, r, sl, "soulmark");
            append_storage_summary(pets_probe, pet.on_stage_storage, r, sl, "onStage");
        }
    }
    oss << "\"battle\":[" << battle_probe.str() << "],\"pets\":["
        << pets_probe.str() << "]}";

    oss << "}";
    return oss.str();
}

std::string BattleContext::getFullStateJson(bool include_pending_input) const {
    // Shared helpers
    auto json_escape = [](const std::string& s) -> std::string {
        std::string out;
        out.reserve(s.size() + 8);
        for (char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default: out += c;
            }
        }
        return out;
    };

    auto append_skills_full = [&](std::ostringstream& oss, const ElfPet& pet) {
        oss << "\"skills\":[";
        for (int i = 0; i < 5; ++i) {
            const auto& skill = pet.skills[i];
            oss << "{"
                << "\"id\":" << skill.id << ","
                << "\"name\":\"" << json_escape(skill.name) << "\","
                << "\"pp\":" << skill.pp << ","
                << "\"maxPp\":" << skill.maxPP << ","
                << "\"power\":" << skill.power << ","
                << "\"accuracy\":" << skill.accuracy << ","
                << "\"type\":" << static_cast<int>(skill.type) << ","
                << "\"priority\":" << skill.priority << ","
                << "\"element\":[" << skill.element[0] << "," << skill.element[1] << "]"
                << "}";
            if (i < 4) oss << ",";
        }
        oss << "]";
    };

    // 嗑药库存（item_id → 数量）序列化为 [{"id":300011,"count":3}, ...]，按 item_id 升序。
    auto append_medicine_stock = [&](std::ostringstream& oss, const MedicineStock& stock) {
        oss << "[";
        bool first = true;
        for (const auto& [item_id, count] : stock) {
            if (!first) oss << ",";
            first = false;
            oss << "{\"id\":" << item_id << ",\"count\":" << count << "}";
        }
        oss << "]";
    };

    auto append_pet_full = [&](std::ostringstream& oss, const ElfPet& pet, int slot, int robot_id) {        const int max_hp = pet.numericalBase[NumericalPropertyIndex::HP];
        oss << "{"
            << "\"slot\":" << slot << ","
            << "\"id\":" << pet.id << ","
            << "\"name\":\"" << json_escape(pet.name) << "\","
            << "\"hp\":" << pet.hp() << ","
            << "\"maxHp\":" << max_hp << ","
            << "\"alive\":" << (pet.hp() > 0 ? "true" : "false") << ","
            << "\"onStage\":" << (on_stage[robot_id] == slot ? "true" : "false") << ","
            // 真实护盾 = ShieldBank 总额；不随旧盾记账字段退役而移除。
            << "\"shield\":" << pet.shield_bank_.total() << ","
            << "\"cover\":" << pet.cover << ","
            << "\"isLocked\":" << (pet.is_locked ? "true" : "false") << ",";
        // Numerical properties
        oss << "\"stats\":{"
            << "\"attack\":" << pet.numericalProperties[NumericalPropertyIndex::PHYSICAL_ATTACK] << ","
            << "\"specialAttack\":" << pet.numericalProperties[NumericalPropertyIndex::SPECIAL_ATTACK] << ","
            << "\"defense\":" << pet.numericalProperties[NumericalPropertyIndex::DEFENSE] << ","
            << "\"specialDefense\":" << pet.numericalProperties[NumericalPropertyIndex::SPECIAL_DEFENSE] << ","
            << "\"speed\":" << pet.numericalProperties[NumericalPropertyIndex::SPEED] << ","
            << "\"hp\":" << pet.numericalProperties[NumericalPropertyIndex::HP]
            << "},";
        oss << "\"baseStats\":{"
            << "\"attack\":" << pet.numericalBase[NumericalPropertyIndex::PHYSICAL_ATTACK] << ","
            << "\"specialAttack\":" << pet.numericalBase[NumericalPropertyIndex::SPECIAL_ATTACK] << ","
            << "\"defense\":" << pet.numericalBase[NumericalPropertyIndex::DEFENSE] << ","
            << "\"specialDefense\":" << pet.numericalBase[NumericalPropertyIndex::SPECIAL_DEFENSE] << ","
            << "\"speed\":" << pet.numericalBase[NumericalPropertyIndex::SPEED] << ","
            << "\"hp\":" << pet.numericalBase[NumericalPropertyIndex::HP]
            << "},";
        oss << "\"levels\":[";
        for (int i = 0; i < kAbilityLevelSlotCount; ++i) {
            oss << ability_levels[robot_id][i];   // 等级本体在 context（见字段注释）
            if (i + 1 < kAbilityLevelSlotCount) oss << ",";
        }
        oss << "],";
        oss << "\"elementalAttributes\":[" << pet.elementalAttributes[0] << "," << pet.elementalAttributes[1] << "],";
        oss << "\"gender\":" << static_cast<int>(pet.gender) << ",";
        oss << "\"soulMark\":{"
            << "\"id\":" << pet.soulMark.id << ","
            << "\"name\":\"" << json_escape(pet.soulMark.name) << "\""
            << "},";
        append_skills_full(oss, pet);
        // Marks
        oss << ",\"marks\":[";
        for (size_t m = 0; m < pet.marks.size(); ++m) {
            oss << "{\"id\":" << pet.marks[m].id
                << ",\"name\":\"" << json_escape(pet.marks[m].name)
                << "\",\"count\":" << pet.marks[m].count << "}";
            if (m + 1 < pet.marks.size()) oss << ",";
        }
        oss << "]";
        // Abnormal states — 从 context 的权威数组读取
        oss << ",\"abnormalStates\":[";
        bool first_ab = true;
        for (int ab_id = 0; ab_id <= kOfficialAbnormalStatusMaxId; ++ab_id) {
            if (abnormal_status_end_round[robot_id][ab_id] > roundCount) {
                int remaining = abnormal_status_end_round[robot_id][ab_id] - roundCount;
                if (!first_ab) oss << ",";
                first_ab = false;
                oss << "{\"id\":" << ab_id
                    << ",\"name\":\"" << json_escape(abnormal_status_name_cn(ab_id))
                    << "\",\"remaining\":" << remaining << "}";
            }
        }
        oss << "]";
        oss << "}";
    };

    // --- Build JSON ---
    std::ostringstream oss;
    oss << "{";

    bool input_idle = true;
    std::size_t buffer_size = 0;
    if (include_pending_input) {
        std::lock_guard<std::mutex> lock(input_mutex);
        input_idle = is_empty;
        buffer_size = is_empty ? 0 : m_buffer.size();
    }

    // Basic info
    oss << "\"uuid\":" << uuid << ",";
    oss << "\"round\":" << roundCount << ",";
    oss << "\"state\":" << static_cast<int>(currentState) << ",";
    oss << "\"stateName\":\"" << state_name_cn(currentState) << "\",";
    oss << "\"needInput\":" << (input_idle && at_input_state() ? "true" : "false") << ",";
    oss << "\"inputPlayer\":" << current_player_id_ << ",";

    // Debug settings
    oss << "\"debug\":{"
        << "\"stepMode\":" << (debug_step_mode ? "true" : "false") << ","
        << "\"breakpoints\":[";
    {
        bool first = true;
        for (int bp : breakpoints) {
            if (!first) oss << ",";
            first = false;
            oss << bp;
        }
    }
    oss << "]},";

    // Need death switch
    const bool need_ds0 = currentState == State::CHOOSE_AFTER_DEATH && input_idle &&
        seerRobot[0].elfPets[on_stage[0]].hp() <= 0;
    const bool need_ds1 = currentState == State::CHOOSE_AFTER_DEATH && input_idle &&
        seerRobot[1].elfPets[on_stage[1]].hp() <= 0;
    oss << "\"needDeathSwitch\":{\"player0\":" << (need_ds0 ? "true" : "false")
        << ",\"player1\":" << (need_ds1 ? "true" : "false") << "},";

    // Player 0 full party
    oss << "\"player0\":{";
    oss << "\"onStage\":" << on_stage[0] << ",";
    oss << "\"medicines\":";
    append_medicine_stock(oss, seerRobot[0].medicines);
    oss << ",";
    oss << "\"aliveCount\":" << seerRobot[0].allive() << ",";
    oss << "\"party\":[";
    for (int slot = 0; slot < 6; ++slot) {
        append_pet_full(oss, seerRobot[0].elfPets[slot], slot, 0);
        if (slot < 5) oss << ",";
    }
    oss << "],";
    // Abnormal status end rounds for current on-stage pet
    oss << "\"abnormalStatusEndRounds\":{";
    {
        bool first = true;
        for (int s = 0; s < kOfficialAbnormalStatusSlotCount; ++s) {
            int end = abnormal_status_end_round[0][s];
            if (end > 0) {
                if (!first) oss << ",";
                first = false;
                oss << "\"" << s << "\":" << end;
            }
        }
    }
    oss << "}";
    oss << "},";

    // Player 1 full party
    oss << "\"player1\":{";
    oss << "\"onStage\":" << on_stage[1] << ",";
    oss << "\"medicines\":";
    append_medicine_stock(oss, seerRobot[1].medicines);
    oss << ",";
    oss << "\"aliveCount\":" << seerRobot[1].allive() << ",";
    oss << "\"party\":[";
    for (int slot = 0; slot < 6; ++slot) {
        append_pet_full(oss, seerRobot[1].elfPets[slot], slot, 1);
        if (slot < 5) oss << ",";
    }
    oss << "],";
    oss << "\"abnormalStatusEndRounds\":{";
    {
        bool first = true;
        for (int s = 0; s < kOfficialAbnormalStatusSlotCount; ++s) {
            int end = abnormal_status_end_round[1][s];
            if (end > 0) {
                if (!first) oss << ",";
                first = false;
                oss << "\"" << s << "\":" << end;
            }
        }
    }
    oss << "}";
    oss << "},";

    // Workspace details
    oss << "\"workspace\":{";
    oss << "\"preemptiveRight\":\"" << (preemptive_right == PreemptiveRight::SEER_ROBOT_1 ? "player0"
            : preemptive_right == PreemptiveRight::SEER_ROBOT_2 ? "player1" : "none") << "\",";
    oss << "\"preemptiveLevel\":[" << ws.preemptive_level[0] << "," << ws.preemptive_level[1] << "],";
    oss << "\"roundChoice\":[";
    oss << "{\"player0\":{\"type\":" << ws.roundChoice[0][0] << ",\"index\":" << ws.roundChoice[0][1] << "}},";
    oss << "{\"player1\":{\"type\":" << ws.roundChoice[1][0] << ",\"index\":" << ws.roundChoice[1][1] << "}}";
    oss << "],";
    oss << "\"lastActions\":[";
    oss << "{\"player0\":{\"type\":" << ws.lastActionType[0] << ",\"index\":" << ws.lastActionIndex[0] << "}},";
    oss << "{\"player1\":{\"type\":" << ws.lastActionType[1] << ",\"index\":" << ws.lastActionIndex[1] << "}}";
    oss << "],";
    oss << "\"damage\":{";
    oss << "\"pending\":{\"attacker\":" << ws.pendingDamage.attackerId
        << ",\"defender\":" << ws.pendingDamage.defenderId
        << ",\"final\":" << ws.pendingDamage.final
        << ",\"isCrit\":" << (ws.pendingDamage.isCrit ? "true" : "false")
        << ",\"isTrueDamage\":" << (ws.pendingDamage.isTrueDamage ? "true" : "false") << "},";
    oss << "\"resolved\":{\"attacker\":" << ws.resolvedDamage.attackerId
        << ",\"defender\":" << ws.resolvedDamage.defenderId
        << ",\"final\":" << ws.resolvedDamage.final
        << ",\"isCrit\":" << (ws.resolvedDamage.isCrit ? "true" : "false")
        << ",\"isTrueDamage\":" << (ws.resolvedDamage.isTrueDamage ? "true" : "false") << "}";
    oss << "},";
    oss << "\"damageReduce\":{";
    oss << "\"player0Add\":[" << ws.damage_reduce_add[0][0] << "," << ws.damage_reduce_add[0][1]
        << "," << ws.damage_reduce_add[0][2] << "," << ws.damage_reduce_add[0][3] << "],";
    oss << "\"player0Mul\":[" << ws.damage_reduce_mul[0][0] << "," << ws.damage_reduce_mul[0][1]
        << "," << ws.damage_reduce_mul[0][2] << "," << ws.damage_reduce_mul[0][3] << "],";
    oss << "\"player1Add\":[" << ws.damage_reduce_add[1][0] << "," << ws.damage_reduce_add[1][1]
        << "," << ws.damage_reduce_add[1][2] << "," << ws.damage_reduce_add[1][3] << "],";
    oss << "\"player1Mul\":[" << ws.damage_reduce_mul[1][0] << "," << ws.damage_reduce_mul[1][1]
        << "," << ws.damage_reduce_mul[1][2] << "," << ws.damage_reduce_mul[1][3] << "]";
    oss << "},";
    oss << "\"viewLevels\":{"
        << "\"player0\":[" << ws.view_levels[0][0] << "," << ws.view_levels[0][1] << "," << ws.view_levels[0][2]
        << "," << ws.view_levels[0][3] << "," << ws.view_levels[0][4] << "," << ws.view_levels[0][5] << "],"
        << "\"player1\":[" << ws.view_levels[1][0] << "," << ws.view_levels[1][1] << "," << ws.view_levels[1][2]
        << "," << ws.view_levels[1][3] << "," << ws.view_levels[1][4] << "," << ws.view_levels[1][5] << "]"
        << "},";
    oss << "\"battleAttrs\":{"
        << "\"player0\":[" << ws.battle_attrs[0][NumericalPropertyIndex::PHYSICAL_ATTACK]
        << "," << ws.battle_attrs[0][NumericalPropertyIndex::SPECIAL_ATTACK]
        << "," << ws.battle_attrs[0][NumericalPropertyIndex::DEFENSE]
        << "," << ws.battle_attrs[0][NumericalPropertyIndex::SPECIAL_DEFENSE]
        << "," << ws.battle_attrs[0][NumericalPropertyIndex::SPEED]
        << "," << ws.battle_attrs[0][NumericalPropertyIndex::HP] << "],"
        << "\"player1\":[" << ws.battle_attrs[1][NumericalPropertyIndex::PHYSICAL_ATTACK]
        << "," << ws.battle_attrs[1][NumericalPropertyIndex::SPECIAL_ATTACK]
        << "," << ws.battle_attrs[1][NumericalPropertyIndex::DEFENSE]
        << "," << ws.battle_attrs[1][NumericalPropertyIndex::SPECIAL_DEFENSE]
        << "," << ws.battle_attrs[1][NumericalPropertyIndex::SPEED]
        << "," << ws.battle_attrs[1][NumericalPropertyIndex::HP] << "]"
        << "},";
    // ── 本回合技能视图 / 攻击凭证（Stage 1 只读序列化，2026-09-27 控制台状态显示开工）──
    // 数据面只传 id/数值：名字解析在客户端（开工文档 §2.1）。skill_exec_result 传枚举 int
    // （SkillExecResult，include/effects/effect.h），客户端按枚举表映射。
    oss << "\"views\":{"
        << "\"skillPowerView\":{"
        << "\"player0\":{" << "\"value\":" << ws.skill_power_view[0].value
        << ",\"rewritten\":" << (ws.skill_power_view[0].rewritten ? "true" : "false") << "},"
        << "\"player1\":{" << "\"value\":" << ws.skill_power_view[1].value
        << ",\"rewritten\":" << (ws.skill_power_view[1].rewritten ? "true" : "false") << "}"
        << "},";
    oss << "\"skillElementView\":{"
        << "\"player0\":[" << ws.skill_element_view[0][0] << "," << ws.skill_element_view[0][1] << "],"
        << "\"player1\":[" << ws.skill_element_view[1][0] << "," << ws.skill_element_view[1][1] << "]"
        << "},";
    oss << "\"skillTypeView\":[" << ws.skill_type_view[0] << "," << ws.skill_type_view[1] << "],";
    oss << "\"petElementView\":{"
        << "\"player0\":[" << ws.view_elementalAttributes[0][0] << "," << ws.view_elementalAttributes[0][1] << "],"
        << "\"player1\":[" << ws.view_elementalAttributes[1][0] << "," << ws.view_elementalAttributes[1][1] << "]"
        << "},";
    oss << "\"mustCrit\":[" << (ws.must_crit[0] ? "true" : "false") << ","
        << (ws.must_crit[1] ? "true" : "false") << "],";
    oss << "\"ignoreShield\":[" << (ws.ignore_shield[0] ? "true" : "false") << ","
        << (ws.ignore_shield[1] ? "true" : "false") << "]";
    oss << "},";
    oss << "\"attackCredentials\":{"
        << "\"player0\":{\"valid\":" << (ws.attack_credential[0].valid ? "true" : "false")
        << ",\"ignoreAttackImmunity\":" << (ws.attack_credential[0].ignore_attack_immunity ? "true" : "false")
        << ",\"ignoreDamageLimit\":" << (ws.attack_credential[0].ignore_damage_limit ? "true" : "false")
        << ",\"forceExecute\":" << (ws.attack_credential[0].force_execute ? "true" : "false")
        << ",\"mustHit\":" << (ws.attack_credential[0].must_hit ? "true" : "false")
        << ",\"level\":" << ws.attack_credential[0].level << "},"
        << "\"player1\":{\"valid\":" << (ws.attack_credential[1].valid ? "true" : "false")
        << ",\"ignoreAttackImmunity\":" << (ws.attack_credential[1].ignore_attack_immunity ? "true" : "false")
        << ",\"ignoreDamageLimit\":" << (ws.attack_credential[1].ignore_damage_limit ? "true" : "false")
        << ",\"forceExecute\":" << (ws.attack_credential[1].force_execute ? "true" : "false")
        << ",\"mustHit\":" << (ws.attack_credential[1].must_hit ? "true" : "false")
        << ",\"level\":" << ws.attack_credential[1].level << "}"
        << "},";
    oss << "\"critHappened\":[" << (crit_happened[0] ? "true" : "false") << ","
        << (crit_happened[1] ? "true" : "false") << "],";
    oss << "\"executingSkillSlot\":[" << executing_skill_slot(0) << "," << executing_skill_slot(1) << "],";
    // Skill resolution status
    oss << "\"skillResolution\":{";
    oss << "\"player0Ready\":" << (ws.skill_resolution_ready[0] ? "true" : "false") << ",";
    oss << "\"player1Ready\":" << (ws.skill_resolution_ready[1] ? "true" : "false") << ",";
    oss << "\"player0Used\":" << (ws.skill_used[0] ? "true" : "false") << ",";
    oss << "\"player1Used\":" << (ws.skill_used[1] ? "true" : "false") << ",";
    oss << "\"player0Attacked\":" << (ws.has_attacked[0] ? "true" : "false") << ",";
    oss << "\"player1Attacked\":" << (ws.has_attacked[1] ? "true" : "false");
    oss << "}";
    oss << "},";

    // Effects tables
    auto append_effect_table = [&](std::ostringstream& oss, const TimedBucket& bucket) {
        oss << "{";
        bool first_state = true;
        for (const auto& [state, per_player] : bucket.all()) {
            for (int p = 0; p < 2; ++p) {
                if (per_player[p].empty()) continue;
                if (!first_state) oss << ",";
                first_state = false;
                oss << "\"" << static_cast<int>(state) << "_p" << p << "\":{";
                oss << "\"state\":" << static_cast<int>(state) << ",";
                oss << "\"stateName\":\"" << state_name_cn(state) << "\",";
                oss << "\"player\":" << p << ",";
                oss << "\"count\":" << per_player[p].size() << ",";
                oss << "\"effects\":[";
                size_t ei = 0;
                for (const auto& [key, eff] : per_player[p]) {
                    (void)key;
                    // Stage 2（开工文档 §三）：条目补审计维度——sourceId 供客户端按来源
                    // 分组折叠（§2.2）；invalidated = ON_STAGE 且 epoch 不符（已被断回合/
                    // 切换作废、等 cleanup 移除的条目，控制台可标灰）；数据面只出原始
                    // 两维 duration/registeredRound，剩余回合客户端自算（§2.1）。
                    const bool invalidated = eff.scope_ == EffectScope::ON_STAGE
                        && eff.valid_id_ != round_effect_valid_id[p];
                    oss << "{"
                        << "\"effectId\":" << eff.getEffectId() << ","
                        << "\"owner\":" << eff.owner() << ","
                        << "\"sourceId\":" << eff.source_id_ << ","
                        << "\"scope\":" << (eff.scope_ == EffectScope::TEAM ? 1 : 0) << ","
                        << "\"isExpired\":" << (eff.isExpired(roundCount) ? "true" : "false") << ","
                        << "\"isRoundEffect\":" << (eff.isRoundEffect() ? "true" : "false") << ","
                        << "\"once\":" << (eff.once_ ? "true" : "false") << ","
                        << "\"actionOneShot\":" << (eff.isActionOneShot() ? "true" : "false") << ","
                        << "\"invalidated\":" << (invalidated ? "true" : "false") << ","
                        << "\"duration\":" << eff.getDurationRounds() << ","
                        << "\"registeredRound\":" << eff.getRegisteredRound();
                    // Stage 2 数据面补全（开工文档 §2.1）：桶条目带 args 整数组，
                    // 客户端按 effect_info 模板 {n} 代入；魂印程序节点的 args 含
                    // 运行时绑定（owner/host_slot），渲染时以 tips 文本为主。
                    if (const Effect* e = eff.getEffect(); e && e->args.int_count > 0) {
                        oss << ",\"args\":[";
                        for (int ai = 0; ai < e->args.int_count; ++ai) {
                            if (ai) oss << ",";
                            oss << e->args.int_args[ai];
                        }
                        oss << "]";
                    }
                    oss << "}";
                    if (ei + 1 < per_player[p].size()) oss << ",";
                    ++ei;
                }
                oss << "]}";
            }
        }
        oss << "}";
    };

    oss << "\"skillEffects\":";
    append_effect_table(oss, skills_effects);
    oss << ",\"soulMarkEffects\":";
    append_effect_table(oss, soul_mark_effects);
    oss << ",\"suitEffects\":";
    append_effect_table(oss, suit_effects);
    oss << ",\"updaterEffects\":";
    append_effect_table(oss, updater_effects);
    oss << ",";  // 上一版漏了这个逗号：soulMarkEffects 直接怼上 "operationLog"，全量状态 JSON 一直非法

    // ── RuleCenter 票（Stage 2 只读序列化，开工文档 §三 Stage 2）──────────────
    // 免疫/盔威封属/③层失效/穿透凭证/概率闸门……全部规则票面以 id+数值导出（§2.1）：
    //   · category/subtype 的名字由客户端按 registry dump 的 ruleCategories/
    //     immunityTypes/sealKinds/chanceTags 固定表解析（引擎固定枚举 → 引擎侧给表）；
    //   · 效果模板名按 sourceEffectId 走 effect_info（同桶条目渠道）；
    //   · 回调载荷（条件盔/池改写/条件免疫）不可序列化，只出"有无"布尔。
    oss << "\"ruleTickets\":[";
    {
        bool first_ticket = true;
        for (const RuleTicket& t : rule_center_.entries()) {
            if (!first_ticket) oss << ",";
            first_ticket = false;
            oss << "{"
                << "\"category\":" << static_cast<int>(t.category) << ","
                << "\"subtype\":" << t.subtype << ","
                << "\"sourceOwner\":" << t.source_owner << ","
                << "\"sourceSlot\":" << t.source_slot << ","
                << "\"sourceEffectId\":" << t.source_effect_id << ","
                << "\"target\":" << t.target << ","
                << "\"scope\":" << (t.scope == EffectScope::TEAM ? 1 : 0) << ","
                << "\"grantId\":" << t.source_id << ","
                << "\"counts\":" << t.remaining_counts << ","
                << "\"rounds\":" << t.remaining_rounds << ","
                << "\"registerRound\":" << t.register_round << ","
                << "\"expired\":" << (rule_center_.is_expired(t, roundCount) ? "true" : "false") << ","
                << "\"soul\":" << (t.soul ? "true" : "false") << ","
                << "\"tier\":" << t.tier;
            // 类别专属载荷（客户端按 category 取用，其余忽略）
            if (is_immunity_category(t.category)) {
                oss << ",\"coverage\":" << t.coverage
                    << ",\"anomalyMask\":" << t.anomaly_mask
                    << ",\"conditional\":" << (t.anomaly_condition || t.anomaly_roll ? "true" : "false");
            } else if (t.category == RuleCategory::SEAL) {
                oss << ",\"penetrable\":" << (t.penetrable ? "true" : "false")
                    << ",\"consumedWhenPierced\":" << (t.consumed_when_pierced ? "true" : "false")
                    << ",\"conditional\":" << (t.condition ? "true" : "false");
            } else if (is_penetrate_category(t.category)) {
                oss << ",\"penLevel\":" << t.pen_level
                    << ",\"ignoreAttackImmunity\":" << (t.pen_ignore_attack_immunity ? "true" : "false")
                    << ",\"ignoreDamageLimit\":" << (t.pen_ignore_damage_limit ? "true" : "false");
            } else if (t.category == RuleCategory::CHANCE_GATE) {
                oss << ",\"thresholdPct\":" << t.chance_threshold_pct
                    << ",\"belowResult\":" << t.chance_below_result
                    << ",\"aboveResult\":" << t.chance_above_result
                    << ",\"sourceMask\":" << t.chance_source_mask;
            } else if (t.category == RuleCategory::ATTACH_BAN) {
                oss << ",\"coverage\":" << t.coverage;
            } else if (t.category == RuleCategory::ANOMALY_POOL_MOD) {
                oss << ",\"poolMod\":" << (t.pool_mod ? "true" : "false");
            } else if (t.category == RuleCategory::HEAL_MOD_PCT) {
                oss << ",\"healModPct\":" << t.heal_mod_pct;
            }
            oss << "}";
        }
    }
    oss << "],";

    // ── 效果显示 G4（2026-11-23）：storage 段（规范 §4 G4）──────────────────
    // 审计面：三个 std::any 存储**全部键**导出——已登记 key（DisplayRegistry）给
    // name/kind/value（decode 或按 kind 通用解码，bad_any_cast → "?"），未登记
    // key 给 registered:false 裸键（C4 优雅降级）。键族 "+side/+owner" 的归属
    // 编在登记名里（如 "蚩庸之锁层数(方1)"）。
    oss << "\"storage\":{";
    auto append_storage_list = [&](std::ostringstream& oss,
                                   const FlatStorage& store,
                                   int robot, int slot, const char* container,
                                   bool registered_only) {
        bool first = true;
        for (const auto& [key, value] : store) {
            const auto* spec = display_reg::DisplayRegistry::instance().find_storage(key);
            if (registered_only && spec == nullptr) {
                continue;
            }
            if (!first) {
                oss << ",";
            }
            first = false;
            oss << "{\"key\":" << key
                << ",\"container\":\"" << container << "\"";
            if (robot >= 0) {
                oss << ",\"robot\":" << robot << ",\"slot\":" << slot;
            }
            if (spec == nullptr) {
                oss << ",\"registered\":false}";
                continue;
            }
            oss << ",\"name\":\"" << json_escape(spec->name_zh)
                << "\",\"kind\":\"" << spec->kind << "\"";
            DecodedValue dv;
            const bool ok = spec->decode != nullptr
                ? spec->decode(value, dv)
                : display_reg::DisplayRegistry::decode_generic(*spec, value, dv);
            oss << ",\"value\":\"" << (ok ? dv.text : "?") << "\"}";
        }
    };
    oss << "\"battle\":[";
    append_storage_list(oss, plugin_storage, -1, -1, "battle", false);
    oss << "],\"pets\":[";
    for (int r = 0; r < 2; ++r) {
        for (int sl = 0; sl < 6; ++sl) {
            const ElfPet& pet = seerRobot[r].elfPets[sl];
            append_storage_list(oss, pet.soulmark_storage, r, sl, "soulmark", false);
            append_storage_list(oss, pet.on_stage_storage, r, sl, "onStage", false);
        }
    }
    oss << "]},";

    // Operation log
    oss << "\"operationLog\":\"" << json_escape(operation_log_) << "\",";

    // 开局预留的 1024 字节不是输入，空闲时记 0。
    oss << "\"bufferInfo\":{"
        << "\"isEmpty\":" << (input_idle ? "true" : "false") << ","
        << "\"bufferSize\":" << buffer_size
        << "},";

    // Operation collection status
    oss << "\"operationCollected\":{"
        << "\"player0\":" << (operation_collected[0] ? "true" : "false") << ","
        << "\"player1\":" << (operation_collected[1] ? "true" : "false")
        << "},";
    // 本收集窗口先交成的一方（-1 = 还没有人交成）
    oss << "\"firstSubmittedSide\":" << static_cast<int>(first_submitted_side);

    oss << "}";
    return oss.str();
}
