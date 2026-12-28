// 99326 — DB effect 792, “先出手时对手当回合攻击技能无效”. Use the complete
// 29049 and 37400 HIT branches; the ticket expires, its source-tagged result does not.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, k792 = 792;
constexpr int kFull = 29049, kPhysical = 37400, kBasic = 10037;
constexpr int kHaste = 20017, kWound = 12886, kDelayed = 10099;
constexpr int kMax = 5000, kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr unsigned kHitSeed = 1234, kMissSeed = 14;

std::array<SeerRobot, 2> fixture(bool first = true) {
    const auto a = scenario::make_pet(1, "caster", {kFull,kPhysical,kBasic,kBasic,kBasic},
                                      first ? 350 : 100, 250, kMax);
    const auto b = scenario::make_pet(2, "opponent", {kBasic,kHaste,kWound,kDelayed,kBasic},
                                      200, 2800, 10000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({a,empty,empty,empty,empty,empty}), SeerRobot({b,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
const Skills& move(const BattleContext& ctx, int side, int slot) { return pet(ctx,side).skills[slot]; }

void check_assembly(const BattleContext& ctx, int slot) {
    const auto& skill = move(ctx,kOwner,slot);
    const bool full = slot == 0;
    CHECK(skill.id == (full ? kFull : kPhysical) && skill.type == (full ? SkillType::Attribute : SkillType::Physical) &&
          skill.priority == 0 && skill.power == (full ? 0 : 130) && skill.maxPP == (full ? 5 : 10) &&
          skill.must_hit == full && skill.accuracy == 95 && skill.critical_strike_rate == 0,
          "both original carriers retain all hit, PP, priority and damage metadata");
    const std::vector<std::pair<int,std::vector<int>>> expected = full ?
        std::vector<std::pair<int,std::vector<int>>>{{191,{4}},{532,{4,3}},{k792,{}}} :
        std::vector<std::pair<int,std::vector<int>>>{{k792,{}}};
    const auto& hit = skill.effectBranches().at(SkillExecResult::HIT);
    const auto& raw = skill.rawEffectRecords();
    CHECK(hit.size() == expected.size() && raw.size() == expected.size(),
          "do not strip or replace the original native co-load: HIT=" << hit.size() << ", raw=" << raw.size());
    for (std::size_t i = 0; i < hit.size(); ++i) {
        const auto& [id,args] = expected[i];
        auto bound = std::vector{kOwner,kFoe};
        bound.insert(bound.end(),args.begin(),args.end());
        const auto& e = hit[i].effect;
        CHECK(raw[i].effect_id == id && raw[i].args == args && e.id == id &&
              e.args.owned_int_args == bound && !e.args.extra && !Skills::is_parsed_unit_effect(e) &&
              EffectFactory::is_clone_audited(e), "exact DB slice and audited native function for each clause: " << id);
    }
    CHECK(move(ctx,kFoe,0).id == kBasic && move(ctx,kFoe,0).must_hit &&
          move(ctx,kFoe,0).effectBranches().empty(), "blocked attack cannot have missed or triggered another clause");
    CHECK(move(ctx,kFoe,1).id == kHaste && move(ctx,kFoe,1).must_hit, "attribute control is native and guaranteed");
    check_native(move(ctx,kFoe,1),4,{4,100,2});
}

bool seal_result(const BattleEvent& e) {
    return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.amount == k792 &&
           e.actor == kOwner && e.target == kFoe;
}

struct Outcome {
    std::array<int,2> pp{}, hp_loss{}, hit{}, invalid{}, red{}, pink{}, heal{};
    std::vector<std::pair<int,int>> uses;
    std::vector<BattleEvent> seals;
    std::uint64_t draws = 0;
    bool operator==(const Outcome&) const = default;
};

Outcome play(auto& game, int owner_slot, int foe_slot) {
    const auto& ctx = game.context();
    fresh_decision(ctx);
    const auto begin = ctx.tape_.samples().size();
    const auto old_draws = ctx.rng().draw_count();
    const auto hp = std::array{pet(ctx,kOwner).hp(),pet(ctx,kFoe).hp()};
    const int owner_pp = owner_slot < 0 ? 0 : move(ctx,kOwner,owner_slot).pp;
    const int foe_pp = move(ctx,kFoe,foe_slot).pp;
    submit(game,kOwner,owner_slot < 0 ? Action::Skip : Action::SelectSkill,std::max(owner_slot,0));
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    Outcome o;
    o.pp = {owner_slot < 0 ? 0 : owner_pp-move(ctx,kOwner,owner_slot).pp,foe_pp-move(ctx,kFoe,foe_slot).pp};
    o.hp_loss = {hp[kOwner]-pet(ctx,kOwner).hp(),hp[kFoe]-pet(ctx,kFoe).hp()};
    o.draws = ctx.rng().draw_count()-old_draws;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (seal_result(e)) {
                CHECK(sample.state == int(State::BATTLE_SECOND_ON_SKILL_HIT),"792 source resolves at the opponent's real second hit phase");
                o.seals.push_back(e);
            }
            if (e.type == EventType::EVENT_SKILL_USED) o.uses.emplace_back(e.actor,e.skill_id);
            if (e.type == EventType::EVENT_HIT) ++o.hit[e.actor];
            if (e.type == EventType::EVENT_SKILL_INVALID) ++o.invalid[e.actor];
            if (e.type == EventType::EVENT_HEAL_RESTORED) o.heal[e.target] += e.amount;
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            if (e.damage_kind == int(DamageKind::NORMAL)) o.red[e.actor] += e.amount;
            if (e.damage_kind == int(DamageKind::PERCENT_VALUE)) o.pink[e.actor] += e.amount;
        }
    }
    CHECK(std::none_of(ctx.rule_center_.entries().begin(),ctx.rule_center_.entries().end(),[](const auto& t) {
        return t.category == RuleCategory::SEAL && t.source_effect_id == k792;
    }),"792 ticket is already gone at the next legal decision, not a retained live seal");
    for (int side : {kOwner,kFoe}) {
        CHECK_EQ(o.hp_loss[side],o.red[1-side]+o.pink[1-side]-o.heal[side],"real red, native pink and actual recovery explain the HP at decision");
    }
    CHECK(ctx.effect_arg_faults.empty(),"complete native assembly has no argument faults");
    return o;
}

void wound(Source& game) {
    auto& ctx = game.context();
    check_native(move(ctx,kFoe,2),5,{1,100,-1});
    const auto prior = play(game,-1,2);
    CHECK(prior.pp == (std::array{0,1}) && prior.uses == (std::vector{std::pair{kFoe,kWound}}) &&
          prior.red[kFoe] > kMax/3 && ctx.ability_levels[kOwner][1] == -1,
          "a real wound gives 532 healing room; the native defense drop remains an independent check: red " << prior.red[kFoe]);
}

int require_block(const Outcome& round, int id) {
    CHECK(round.pp == (std::array{1,1}) && round.uses == (std::vector{std::pair{kOwner,id},std::pair{kFoe,kBasic}}) &&
          round.hit == (std::array{1,0}) && round.invalid == (std::array{0,1}) && round.red[kFoe] == 0 &&
          round.seals.size() == 1 && round.seals.front().blocked && round.seals.front().grant_id > 0,
          "792 blocks the real later attack; both actions still spend PP and only the opponent is invalid");
    return round.seals.front().grant_id;
}

void require_copied_result(const BattleContext& ctx, int round, const BattleEvent& expected) {
    int matches = 0;
    for (const auto& sample : ctx.tape_.samples()) {
        if (sample.round != round || sample.state != int(State::BATTLE_SECOND_ON_SKILL_HIT)) continue;
        for (const auto& e : sample.events) if (seal_result(e) && e == expected && e.blocked) ++matches;
    }
    CHECK_EQ(matches,1,"792 retained result: exact source-tagged blocked action and grant id must survive at the decision");
}

int clone_and_continue(int slot) {
    Source mother(fixture(),kHitSeed), independent(fixture(),kHitSeed);
    const auto& root = mother.context();
    const bool full = slot == 0;
    const int id = full ? kFull : kPhysical;
    check_assembly(root,slot);
    if (full) {
        wound(mother);
        wound(independent);
    } else {
        SbsRng next(root.rng());
        CHECK(next.next()%100 < 95,"unedited 37400 genuinely passes its natural hit roll");
    }
    const int history_round = root.roundCount;
    const auto cast = play(mother,slot,0);
    const int grant = require_block(cast,id);
    CHECK(cast == play(independent,slot,0),"a separately started same-seed battle reproduces the exact first block");
    if (full) {
        CHECK(cast.red[kOwner] == 0 && cast.heal[kOwner] == kMax/3 && cast.pink[kOwner] == kMax/3 &&
              root.ability_levels[kOwner][1] == -1 &&
              root.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT) &&
              std::any_of(root.rule_center_.entries().begin(),root.rule_center_.entries().end(),[](const auto& t) {
                  return t.category == RuleCategory::REFLECT && t.source_effect_id == 191 && t.target == kOwner;
              }),"29049 preserves 191 (native immunity and reflect) and 532:{4,3} (separate heal and pink, no drop clear)");
    } else {
        CHECK(cast.red[kOwner] > 0 && cast.hp_loss[kOwner] == 0 && cast.hp_loss[kFoe] == cast.red[kOwner] &&
              cast.pink[kOwner] == 0 && cast.heal[kOwner] == 0 && cast.draws == 2,
              "37400 lands its native red with just the real accuracy and damage draws");
    }

    const Checkpoint parked(root);
    parked.matches(independent.context(),"independent battle agrees at the first legal decision");
    CHECK(root.rng().draw_count() == independent.context().rng().draw_count(),"exact source RNG cursor agrees");
    auto fork = mother.clone();
    auto sibling = mother.clone();
    auto& replay = fork->context();
    const auto& alternative = sibling->context();
    const auto& event = cast.seals.front();
    require_copied_result(root,history_round,event);
    // MUT insertion point: clone admission succeeded; the live 792 ticket has expired.
    require_copied_result(replay,history_round,event);
    require_copied_result(alternative,history_round,event);
    parked.matches(replay,"full copied checkpoint including the recorded invalid action and depleted PP");
    parked.matches(alternative,"independent sibling starts at the identical checkpoint");

    const auto other = play(*sibling,2,1);
    CHECK(other.pp == (std::array{1,1}) && other.uses == (std::vector{std::pair{kOwner,kBasic},std::pair{kFoe,kHaste}}) &&
          other.hit == (std::array{1,1}) && other.invalid == (std::array{0,0}) && other.seals.empty() &&
          other.red[kOwner] > 0 && other.red[kFoe] == 0 && alternative.ability_levels[kFoe][kSpeed] == 2 &&
          move(alternative,kFoe,0).pp == move(root,kFoe,0).pp,
          "the sibling really chooses a different skill: haste lands, no red, no spending the attack's PP");
    const Checkpoint sibling_done(alternative);
    parked.matches(replay,"taking the alternate action does not change the normal fork");
    const auto recovered = play(*fork,2,0);
    parked.matches(independent.context(),"advancing the fork does not advance the fresh independent battle");
    CHECK(recovered == play(independent,2,0) && recovered.pp == (std::array{1,1}) &&
          recovered.hit == (std::array{1,1}) && recovered.invalid == (std::array{0,0}) && recovered.seals.empty() &&
          recovered.red[kFoe] > 0 && recovered.red[kOwner] > 0 && replay.ability_levels[kFoe][kSpeed] == 0,
          "without recast, the exact attack formerly blocked by 792 spends PP and deals red after natural expiry");
    if (full) CHECK(recovered.pink[kOwner] == recovered.heal[kOwner] && recovered.heal[kOwner] > 0,
                    "the real 532 co-load survives independently of expired 792");
    CHECK(replay.rng().draw_count() == independent.context().rng().draw_count() &&
          replay.rng().draw_count() == alternative.rng().draw_count()+1,"exact RNG draws follow the actual red versus haste choices");
    require_copied_result(replay,history_round,event);
    require_copied_result(alternative,history_round,event);
    Checkpoint(independent.context()).matches(replay,"same genuine action continuation reproduces HP, PP, timers, tape and RNG");
    if (!full) {
        // No co-carriers allocated handles in this battle. A fresh seal after a
        // completely unsealed round must take the next copied handle, not reuse the old one.
        SbsRng next(replay.rng());
        CHECK(next.next()%100 < 95,"the later 37400 also lands on its natural roll");
        const auto reapplied = play(*fork,slot,0);
        CHECK_EQ(require_block(reapplied,id),grant+1,"792 regrant observes the retained rule allocation cursor without retaining the old ticket");
        CHECK(reapplied == play(independent,slot,0),"the later authentic regrant matches the fresh independent continuation");
        require_copied_result(replay,history_round,event);
        Checkpoint(independent.context()).matches(replay,"independent regrant has the same new handle and original history");
        std::cout << "[99326] 37400 fresh grant=" << reapplied.seals.front().grant_id << " after expired grant=" << grant << std::endl;
    }
    parked.matches(root,"neither real continuation changes the original decision");
    sibling_done.matches(alternative,"normal continuation cannot change the alternate result");
    std::cout << "[99326] carrier=" << id << " grant=" << grant << " blocked foe PP=" << cast.pp[kFoe]
              << " red=" << cast.red[kOwner] << '/' << cast.red[kFoe] << " heal/pink=" << cast.heal[kOwner]
              << '/' << cast.pink[kOwner] << " next foe red=" << recovered.red[kFoe]
              << " alternate foe speed=" << alternative.ability_levels[kFoe][kSpeed] << std::endl;
    return grant;
}

void controls(int first_grant) {
    Source late(fixture(false),kHitSeed), attr(fixture(),kHitSeed), miss(fixture(),kMissSeed);
    const auto later = play(late,1,0);
    CHECK(later.pp == (std::array{1,1}) && later.uses == (std::vector{std::pair{kFoe,kBasic},std::pair{kOwner,kPhysical}}) &&
          later.hit == (std::array{1,1}) && later.invalid == (std::array{0,0}) && later.seals.empty() &&
          later.red[kFoe] > 0 && later.red[kOwner] > 0,"native 37400 goes second and cannot retroactively block prior red");
    const auto haste = play(attr,1,1);
    CHECK(haste.pp == (std::array{1,1}) && haste.uses == (std::vector{std::pair{kOwner,kPhysical},std::pair{kFoe,kHaste}}) &&
          haste.hit == (std::array{1,1}) && haste.invalid == (std::array{0,0}) && haste.seals.empty() &&
          haste.red[kOwner] > 0 && haste.red[kFoe] == 0 && attr.context().ability_levels[kFoe][kSpeed] == 2,
          "even when a genuine hit is first, the opponent's attribute action is not sealed");
    SbsRng rng(miss.context().rng());
    const int roll = rng.next()%100;
    CHECK(roll >= 95,"genuine native 95-accuracy miss without editing accuracy or injecting evasion");
    const auto whiff = play(miss,1,0);
    CHECK(whiff.pp == (std::array{1,1}) && whiff.uses == (std::vector{std::pair{kOwner,kPhysical},std::pair{kFoe,kBasic}}) &&
          whiff.hit == (std::array{0,1}) && whiff.invalid == (std::array{1,0}) && whiff.seals.empty() &&
          whiff.red[kOwner] == 0 && whiff.red[kFoe] > 0 && whiff.draws == 2,"a real miss never executes the HIT seal clause");

    // Different real priority grants 37400 first action in each conclusive follow-up.
    // The emitted grant handle proves the second-mover and miss paths did not even allocate a ticket.
    for (auto* game : {&late,&miss,&attr}) {
        auto& ctx = game->context();
        const auto& delayed = move(ctx,kFoe,3);
        CHECK(delayed.id == kDelayed && delayed.priority == -1 && delayed.accuracy == 100 && delayed.effectBranches().empty(),
              "native slower attack makes an observable first cast after each control");
        SbsRng expected(ctx.rng());
        CHECK(expected.next()%100 < 95,"control follow-up 37400 lands without modifying the RNG");
        const auto next = play(*game,1,3);
        CHECK(next.pp == (std::array{1,1}) && next.uses == (std::vector{std::pair{kOwner,kPhysical},std::pair{kFoe,kDelayed}}) &&
              next.invalid == (std::array{0,1}) && next.red[kFoe] == 0 && next.seals.size() == 1 && next.seals[0].blocked,
              "genuine delayed attack is blocked by the new, not old, ticket");
        CHECK_EQ(next.seals[0].grant_id,first_grant + int(game == &attr),
                 "later and miss paths allocated no 792 grant; first-hit attribute path granted exactly one unused ticket");
        std::cout << "[99326] control=" << (game == &late ? "later" : game == &miss ? "miss" : "attribute")
                  << " next grant=" << next.seals[0].grant_id << std::endl;
    }
    std::cout << "[99326] native 95% miss roll=" << roll << " foe red=" << whiff.red[kFoe] << std::endl;
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    clone_and_continue(0);
    const int first_grant = clone_and_continue(1);
    controls(first_grant);
}
