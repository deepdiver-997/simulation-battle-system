#include <server/legal_actions.h>

#include <db/official_data_repository.h>
#include <entities/seer-robot.h>
#include <entities/skills.h>
#include <fsm/battleContext.h>
#include <fsm/switch_legality.h>

namespace server {
namespace {

constexpr char kActiveSwitchBlocked[] = "active_switch_blocked";

const char* selection_reason(SkillSelectionResult r) {
    switch (r) {
        case SkillSelectionResult::SELECTABLE: return "";
        case SkillSelectionResult::PP_EMPTY: return "pp_empty";
        case SkillSelectionResult::LOCKED: return "locked";
    }
    return "unknown";
}

}  // namespace

bool player_must_switch_pet(const BattleContext& ctx, int player) {
    if (player < 0 || player > 1) {
        return false;
    }
    if (ctx.currentState != State::CHOOSE_AFTER_DEATH) {
        return false;
    }
    const int slot = ctx.on_stage[player];
    if (slot < 0 || slot >= 6) {
        return false;
    }
    return ctx.seerRobot[player].elfPets[slot].hp() <= 0;
}

bool has_any_legal_action(const LegalActions& legal) {
    if (!legal.can_act) {
        return false;
    }
    // 强制驱逐锁面板（2026-11-21 天尊线）：合法动作被**有意**收窄到只剩"空过"——
    // 这是设计语义不是引擎死路，不能落进下面的全灭兜底（room 的 engine_no_legal_action
    // 会误把对局收场）。can_skip=true + expel_locked=true ⇒ 恒有一个合法动作（空过）。
    if (legal.expel_locked) {
        return legal.can_skip;
    }
    // 必须换宠时只看精灵：FSM 在 CHOOSE_AFTER_DEATH 只接受 CHOOSE_PET
    // （computed legal 里技能/药剂那档已按 must_choose_pet 标成不可用）。
    for (const auto& p : legal.pets) {
        if (p.usable) {
            return true;
        }
        // 原本可换的槽仅因临时主动锁切而不可选：允许空过，不误判引擎死路。
        if (!legal.must_choose_pet && legal.can_skip && p.reason == kActiveSwitchBlocked) {
            return true;
        }
    }
    if (legal.must_choose_pet) {
        return false;
    }
    for (const auto& s : legal.skills) {
        if (s.usable) {
            return true;
        }
    }
    for (const auto& m : legal.medicines) {
        if (m.usable) {
            return true;
        }
    }
    return false;
}

LegalActions compute_legal_actions(const BattleContext& ctx, int player) {
    LegalActions out;
    if (player < 0 || player > 1) {
        out.reason = "bad_player";
        return out;
    }

    // 与 BattleContext::need_input 同一口径：缓冲区里没有待解析的输入 = "正等着输入"。
    const bool waiting = !ctx.input_pending()
        && (ctx.currentState == State::OPERATION_CHOOSE_SKILL_MEDICAMENT
            || ctx.currentState == State::CHOOSE_AFTER_DEATH);

    // 没轮到 / 没在等输入 → 预提交视角：列表照给（当下快照），can_act=false。
    // 调试台要"先给对手交换宠、再给自己交"这类自由顺序 —— 提前交的动作进 ctx 的输入
    // 缓冲区，FSM 按到达顺序解析（见 Room::submit_action），不受"轮到谁"限制。
    bool prospective = false;
    if (!waiting) {
        prospective = true;
    } else if (ctx.currentState == State::CHOOSE_AFTER_DEATH) {
        // ⚠️ 死亡换宠期只等"场上精灵倒了"的那一方，判据不能都用 current_player_id_：
        //   谁的宠物倒了谁换，照 current_player_id_ 提示会让健康一侧去换、败方永不换。
        if (!player_must_switch_pet(ctx, player)) {
            out.reason = "your_on_stage_pet_is_alive";
            return out;
        }
    } else if (ctx.current_player_id_ != player) {
        prospective = true;
    }

    const int slot = ctx.on_stage[player];
    if (slot < 0 || slot >= 6) {
        out.reason = "no_on_stage_pet";
        return out;
    }
    const ElfPet& pet = ctx.seerRobot[player].elfPets[slot];

    out.can_act = !prospective;
    out.prospective = prospective;
    out.reason = prospective ? "prospective" : "";
    out.must_choose_pet = !prospective && (ctx.currentState == State::CHOOSE_AFTER_DEATH);
    // ★ 强制驱逐锁面板（2026-11-21 天尊线）：forced_expel_pending 置位的侧，合法集合
    //   只剩"空过"——官方表现是面板禁止选择、只留跳过按钮。与 FSM 收包校验（只认 NONE）
    //   同源双消费（battleFsm.cpp 收包处注释）。死切期不锁（must_choose_pet 优先：
    //   己方宠倒了要先补位，驱逐对象已死、锚点守卫会自然放弃驱逐——口径 TBD 记档）。
    out.expel_locked = !prospective && !out.must_choose_pet
                       && ctx.forced_expel_pending[player] != 0;
    // D1（2026-10-01 死切改造）：死切期合法操作 = 仅 CHOOSE_PET —— 跳过不出现在
    // 合法集合里（FSM 对 NONE 回 "Error: must choose pet"，这里从源头不给这个选项）。
    out.can_skip = !out.must_choose_pet;

    // 技能：两个门槛都要过 —— FSM 的 operation() 先用 skill_usable 做第一道闸，
    // 通过后再用 query_selectable 做"PP/锁定"第二道（不过会回"请重选"）。
    // 这里如实报告两道闸的结果，前端才不会给出会被拒的按钮。
    //
    // ⚠️ 死亡换宠时点（CHOOSE_AFTER_DEATH）FSM 只接受 CHOOSE_PET，发技能会回
    //    "Error: must choose pet"。所以这一档把技能/药剂一律标成不可用 ——
    //    否则合法动作集等于在邀请客户端发一个注定被拒的动作。
    for (int i = 0; i < 5; ++i) {
        const Skills& sk = pet.skills[i];
        LegalSkill s;
        s.index = i;
        s.id = sk.id;
        s.name = sk.name;
        s.pp = sk.pp;
        s.max_pp = sk.maxPP;

        if (out.must_choose_pet) {
            s.usable = false;
            s.reason = "must_choose_pet";
        } else if (out.expel_locked) {
            s.usable = false;
            s.reason = "expel_locked";
        } else if (!sk.skill_usable(&ctx, player)) {
            s.usable = false;
            s.reason = "unusable";
        } else {
            const SkillSelectionResult sel = sk.query_selectable(&ctx, player);
            s.usable = (sel == SkillSelectionResult::SELECTABLE);
            s.reason = selection_reason(sel);
        }
        out.skills.push_back(std::move(s));
    }

    // 菜单与 FSM 共用主动锁切判据；预提交视角也要反映当前锁切，死后补位则绕过。
    // 就算选的是当前槽（no-op），FSM 在主动锁切期间也会拒绝该包。
    const bool active_switch_blocked = ctx.currentState != State::CHOOSE_AFTER_DEATH &&
                                       !out.expel_locked && battle_rules::is_active_switch_blocked(ctx, player);
    for (int i = 0; i < 6; ++i) {
        const ElfPet& p = ctx.seerRobot[player].elfPets[i];
        LegalPet lp;
        lp.slot = i;
        lp.id = p.id;
        lp.name = p.name;
        lp.hp = p.hp();
        lp.max_hp = p.numericalBase[NumericalPropertyIndex::HP];
        lp.on_stage = (i == slot);
        if (p.hp() <= 0) {
            lp.usable = false;
            lp.reason = "fainted";
        } else if (out.expel_locked) {
            // 锁面板下换宠列表整体不可选（含健康的替补）——FSM 收包也只认 NONE，
            // 如实标记，前端才不会给出会被拒的按钮。
            lp.usable = false;
            lp.reason = "expel_locked";
        } else if (p.is_locked) {
            lp.usable = false;
            lp.reason = "locked";
        } else if (active_switch_blocked) {
            lp.usable = false;
            lp.reason = kActiveSwitchBlocked;
        } else {
            lp.usable = true;
        }
        out.pets.push_back(std::move(lp));
    }

    // 药剂：与 SeerRobot::use_medicine 同口径（数量 > 0；精灵已死不能嗑）。
    // index = 嗑药库存(按 item_id 升序)位次 —— 客户端提交 USE_MEDICINE 时原样带回。
    // 死亡换宠时点同样一律不可用（FSM 只收 CHOOSE_PET）。
    const SeerRobot& robot = ctx.seerRobot[player];
    int medicine_index = 0;
    for (const auto& [item_id, count] : robot.medicines) {
        LegalMedicine lm;
        lm.index = medicine_index++;
        lm.item_id = item_id;
        if (auto item = official_data::OfficialDataStore::instance().repository()
                             .load_battle_item(item_id)) {
            lm.name = item->name;
        }
        lm.count = count;
        lm.usable = !out.must_choose_pet && !out.expel_locked && (count > 0) && (pet.hp() > 0);
        out.medicines.push_back(std::move(lm));
    }

    return out;
}

}  // namespace server
