// Clone audit: full SQLite 30932 [1207,478] [1,3,2]. Two real uses of
// 20065 supply +2 accuracy for the steal; no boosts is the gate control.
// A distinct real +2 attack on the next round exposes the reversal without
// touching the permanent native selection priorities already in the bucket.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
using Stages = std::array<int, BattleContext::kAbilityLevelSlotCount>;
using Uses = std::vector<std::pair<int,int>>;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1207, kSeal = 478, kAccuracy = 5;
constexpr int kCarrier = 30932, kNormal = 10037, kFast = 10031, kBoost = 20065, kNextFast = 10060;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr std::uint64_t kWindowKey = (std::uint64_t{kEffect} << 32) | kEffect;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"steal owner",{kCarrier,kNormal,kNormal,kNormal,kNormal},140,220,7200);
    const auto foe = scenario::make_pet(2,"steal target",{kFast,kBoost,kNextFast,kFast,kFast},240,180,7400);
    const auto reserve = scenario::make_pet(3,"owner reserve",{kNormal,kNormal,kNormal,kNormal,kNormal},140,220,7200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}), SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

Stages accuracy_only(int level) {
    Stages result{};
    result[kAccuracy] = level;
    return result;
}

Stages stages(const BattleContext& ctx, int side) {
    Stages result{};
    std::copy_n(ctx.ability_levels[side],result.size(),result.begin());
    return result;
}

Uses skill_uses(const BattleContext& ctx, std::size_t from) {
    Uses uses;
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_SKILL_USED) uses.emplace_back(e.actor,e.skill_id);
        return false;
    });
    return uses;
}

void turn(auto& game, Action own, int own_slot, Action foe, int foe_slot) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    fresh_decision(ctx);
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real inputs complete precisely one round");
}

void base_selection_only(const Skills& skill) {
    const auto& selection = skill.selection_effects();
    CHECK(selection.size() == 1 && selection.front().registerState == kTiming &&
              Skills::is_base_priority_effect(selection.front().effect) && skill.carryEffects.empty(),
          "the original selection/secondary nodes were not removed or replaced");
}

void check_carrier(const Skills& move) {
    CHECK(move.id == kCarrier && move.type == SkillType::Physical && move.power == 85 && move.accuracy == 100 &&
              !move.must_hit && move.priority == 3 && move.maxPP == 20 && move.critical_strike_rate == 0.0f,
          "30932 has original non-forced aim, +3 priority, 20 PP and physical power 85");
    base_selection_only(move);
    const auto& branches = move.effectBranches();
    for (const auto& [result,nodes] : branches)
        CHECK(result == SkillExecResult::HIT || nodes.empty(),"no native non-HIT clause was replaced");
    const auto& hit = branches.at(SkillExecResult::HIT);
    CHECK(hit.size() == 2,"both real clauses of 30932 remain present");
    const auto& steal = hit[0].effect;
    const auto& seal = hit[1].effect;
    CHECK((steal.id == kEffect && seal.id == kSeal && EffectFactory::is_clone_audited(steal) &&
           EffectFactory::is_clone_audited(seal) && !steal.args.extra && !seal.args.extra &&
           !Skills::is_parsed_unit_effect(steal) && !Skills::is_parsed_unit_effect(seal) &&
           steal.args.owned_int_args == std::vector{kOwner,kFoe,1,3} &&
           seal.args.owned_int_args == std::vector{kOwner,kFoe,2}),
          "native 1207 then 478 preserve the exact ordered SQLite slices");
}

void check_attack(const Skills& move, int id, int power, int priority, int pp, bool must_hit) {
    CHECK(move.id == id && move.type == SkillType::Physical && move.power == power && move.accuracy == 100 &&
              move.must_hit == must_hit && move.priority == priority && move.maxPP == pp && move.critical_strike_rate == 0.0f,
          "the real attack probe retains its original aim, priority, and PP");
    base_selection_only(move);
    for (const auto& [result,nodes] : move.effectBranches())
        CHECK(nodes.empty(),"the real ordering probes have no other HIT or failure effect");
}

const ContinuousEffect* window(const BattleContext& ctx) {
    const auto& nodes = ctx.skills_effects.at(kTiming,kOwner);
    const auto it = nodes.find(kWindowKey);
    return it == nodes.end() ? nullptr : &it->second;
}

void check_window(const BattleContext& ctx, int start) {
    const auto* n = window(ctx);
    CHECK(n && n->getRegisteredRound() == start && n->getDurationRounds() == 1 &&
              n->getTriggerState() == kTiming && n->owner() == kOwner && n->source_id_ == kEffect &&
              n->scope_ == EffectScope::ON_STAGE && n->valid_id_ == ctx.round_effect_valid_id[kOwner] &&
              n->isRoundEffect() && !n->once_ && !n->isExpired(ctx.roundCount),
          "the actual next-round node keeps its original timing, caster owner, epoch, and one-round lifetime");
    const auto& e = *n->getEffect();
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[0].effect;
    CHECK((e.id == kEffect && e.logic == cast.logic && EffectFactory::is_clone_audited(e) && e.left_round == 1 &&
           !e.args.extra && e.args.owned_int_args == std::vector{kOwner,kFoe,3} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3}),
          "the live 1207 node uses its registered identity and an owned phase tag, not current FSM state");
}

int seal_grant(const BattleContext& ctx, int remaining) {
    int count = 0, grant = 0;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id != kSeal) continue;
        ++count;
        CHECK(t.category == RuleCategory::SEAL && t.subtype == int(SealKind::SEAL_ATTRIBUTE) &&
                  t.source_owner == kOwner && t.source_slot == -1 && t.target == kFoe &&
                  t.scope == EffectScope::ON_STAGE && t.source_valid_id == ctx.round_effect_valid_id[kOwner] &&
                  t.is_round_type() && t.remaining_rounds == remaining && t.remaining_counts == 0 &&
                  t.penetrable && !t.consumed_when_pierced && !t.condition && t.source_id > 0,
              "original 478 coeffect is the caster's own unconditional round seal; preserve its grant and epoch");
        grant = t.source_id;
    }
    CHECK_EQ(count,int(remaining > 0),"the complete carrier's original 478 coeffect lives and ages independently");
    return grant;
}

int prepare(Source& game, bool boosted) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& boost = pet(ctx,kFoe).skills[1];
    const auto& attack = pet(ctx,kFoe).skills[0];
    check_carrier(move);
    check_attack(attack,kFast,60,2,10,false);
    check_native(boost,4,{kAccuracy,100,1});
    base_selection_only(boost);
    CHECK(boost.id == kBoost && boost.type == SkillType::Attribute && boost.must_hit && boost.accuracy == 100 &&
              boost.priority == 0 && boost.maxPP == 40 && boost.power == 0 && boost.pp == 40 && move.pp == 20,
          "actual unaltered Aim is the entire basic boost and all original PP are loaded");
    for (int level : {1,2}) {
        const auto from = ctx.tape_.samples().size();
        turn(game,Action::Skip,0,boosted ? Action::SelectSkill : Action::Skip,1);
        CHECK((skill_uses(ctx,from) == (boosted ? Uses{{kFoe,kBoost}} : Uses{})) &&
                  stages(ctx,kOwner) == accuracy_only(0) && stages(ctx,kFoe) == accuracy_only(boosted ? level : 0) &&
                  boost.pp == 40 - (boosted ? level : 0) && !window(ctx),
              "each real 20065 use earns exactly one target accuracy stage; the skipped control stays neutral");
    }
    const auto from = ctx.tape_.samples().size();
    const int owner_hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp(), round = ctx.roundCount;
    turn(game,Action::SelectSkill,0,Action::SelectSkill,0);
    CHECK((skill_uses(ctx,from) == Uses{{kOwner,kCarrier},{kFoe,kFast}}) &&
              ctx.ws.preemptive_level[kOwner] == 3 && ctx.ws.preemptive_level[kFoe] == 2 &&
              owner_hp > pet(ctx,kOwner).hp() && foe_hp > pet(ctx,kFoe).hp() && move.pp == 19 && attack.pp == 9,
          "unforced real 30932 hits and spends one PP; original +3 beats +2 before the next-round effect");
    CHECK(stages(ctx,kOwner) == accuracy_only(boosted ? 4 : 0) && stages(ctx,kFoe) == accuracy_only(0),
          "1207 removes the target's real +2 and doubles it to exactly +4 on the owner; no boost does nothing");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.actor == kOwner && e.target == kFoe &&
               e.amount == 1 && e.stat_loss_kind == 1;
    }),int(boosted),"actual steal reports the source, target and one stolen stat family only if eligible");
    if (boosted) check_window(ctx,round+1);
    else CHECK(!window(ctx),"no target boost means no 1207 priority node, despite the actual hit and 478 grant");
    std::cout << "1207 cast: boost=" << boosted << " owner accuracy=" << stages(ctx,kOwner)[kAccuracy]
              << " target accuracy=" << stages(ctx,kFoe)[kAccuracy] << " priority=+3/+2" << std::endl;
    return seal_grant(ctx,1);
}

void duel(auto& game, bool penalty) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx,kOwner).skills[1];
    const auto& foe = pet(ctx,kFoe).skills[2];
    check_attack(own,kNormal,60,0,20,true);
    check_attack(foe,kNextFast,50,2,20,false);
    const int a = own.pp, b = foe.pp, owner_hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp(), round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::SelectSkill,1,Action::SelectSkill,2);
    const auto uses = skill_uses(ctx,from);
    std::cout << "1207 duel: round=" << round << " expected penalty=" << penalty
              << " effective priority=" << ctx.ws.preemptive_level[kOwner] << '/' << ctx.ws.preemptive_level[kFoe]
              << " first actor=" << (uses.empty() ? -1 : uses.front().first) << std::endl;
    CHECK(uses == (penalty ? Uses{{kOwner,kNormal},{kFoe,kNextFast}} : Uses{{kFoe,kNextFast},{kOwner,kNormal}}),
          "1207 actual next-round 10037/10060 action order: -3 reverses the genuine attack order");
    // The native permanent selection nodes retain 30932's +3 and 10031's +2.
    // The selected attacks add 10037's +0 and 10060's +2, so 1207 makes +4 become +1.
    CHECK(ctx.ws.preemptive_level[kOwner] == 3 && ctx.ws.preemptive_level[kFoe] == (penalty ? 1 : 4) &&
              ctx.is_second_mover(kFoe) == penalty && own.pp == a-1 && foe.pp == b-1,
          "true effective priorities, first mover and both PP expenditures match the native attacks");
    std::vector<int> red_actors;
    std::array<int,2> red{};
    count_events(ctx,from,[&](const auto& e) {
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.damage_kind == int(DamageKind::NORMAL)) {
            red_actors.push_back(e.actor);
            red[e.target] += e.amount;
        }
        return false;
    });
    CHECK((red_actors == std::vector{uses[0].first,uses[1].first} && red[kOwner] > 0 && red[kFoe] > 0 &&
           owner_hp - pet(ctx,kOwner).hp() == red[kOwner] && foe_hp - pet(ctx,kFoe).hp() == red[kFoe]),
          "ordered actual red damage and HP confirm both executed attacks, not just a priority flag");
    // Cleanup runs before the round counter advances; the spent node is
    // already expired at the next decision and swept on that subsequent turn.
    if (penalty) {
        const auto* spent = window(ctx);
        CHECK(spent && spent->getRegisteredRound() == round && spent->isExpired(ctx.roundCount),
              "the original 1207 node becomes ineligible after exactly one round");
    } else {
        CHECK(!window(ctx),"no live or retained 1207 node remains after the subsequent cleanup");
    }
    seal_grant(ctx,0);
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    std::array<Stages,2> levels;
    std::array<int,2> epochs;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)),
        levels{stages(ctx,kOwner),stages(ctx,kFoe)},epochs{ctx.round_effect_valid_id[kOwner],ctx.round_effect_valid_id[kFoe]} {}
    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx,label);
        CHECK((timers == ctx.abnormal_status_end_round && rng == cursor(ctx) &&
                  levels == std::array{stages(ctx,kOwner),stages(ctx,kFoe)} &&
                  epochs == std::array{ctx.round_effect_valid_id[kOwner],ctx.round_effect_valid_id[kFoe]}),
              label << ": raw status timers, stat levels, epochs and RNG cursor");
    }
};

void alternate_play(BattleCloneBranch& game, int grant) {
    const auto& ctx = game.context();
    const auto& boost = pet(ctx,kFoe).skills[1];
    const int pp = boost.pp;
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::SelectSkill,1,Action::SelectSkill,1);
    CHECK(stages(ctx,kFoe) == accuracy_only(0) && boost.pp == pp-1 &&
              count_events(ctx,from,[&](const auto& e) {
                  return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.actor == kOwner && e.target == kFoe &&
                         e.amount == kSeal && e.blocked && e.grant_id == grant;
              }) == 1,
          "the untouched 478 grant actually blocks a genuine same-window 20065 on the sibling");
    seal_grant(ctx,0);
    const int epoch = ctx.round_effect_valid_id[kOwner];
    turn(game,Action::ChoosePet,1,Action::SelectSkill,1);
    CHECK(ctx.on_stage[kOwner] == 1 && ctx.round_effect_valid_id[kOwner] > epoch && !window(ctx) &&
              stages(ctx,kOwner) == accuracy_only(0) && stages(ctx,kFoe) == accuracy_only(1) && boost.pp == pp-2,
          "a real caster switch resets its stages; real 20065 recovers after the seal's natural expiry");
    std::cout << "1207 sibling: 478 blocked real Aim, then caster switched and expired seal allowed +1" << std::endl;
}

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), neutral(fixture(),1234u);
    const int grant = prepare(mother,true);
    CHECK_EQ(prepare(direct,true),grant,"independent same-seed play produces the same original 478 grant");
    prepare(neutral,false);
    duel(neutral,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent same-seed complete carriers at the legal fork decision");
    const auto& display = parked.base.state.at("ruleTickets");
    CHECK(std::any_of(display.begin(),display.end(),[&](const auto& entry) {
        return entry.at("sourceEffectId") == kSeal && entry.at("grantId") == grant && entry.at("rounds") == 1;
    }),"fullstate retains the real companion effect's displayed ticket and handle");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_window(replay,root.roundCount);
    CHECK_EQ(seal_grant(replay,1),grant,"legal fork preserves the companion grant alongside the actual 1207 node");
    parked.matches(replay,"successful untouched fork agrees with the original live decision");
    std::cout << "1207 legal fork admitted with armed priority node and original 478 grant=" << grant << std::endl;
    auto sibling = mother.clone();
    alternate_play(*sibling,grant);
    const Exact alternate(sibling->context());
    parked.matches(root,"the separate real action and switch cannot change the mother");
    parked.matches(replay,"the separate real action and switch cannot change the replay");

    for (bool penalty : {true,false}) {
        const Exact prior(direct.context());
        duel(*fork,penalty);
        prior.matches(direct.context(),"fork actions cannot advance independent real play");
        duel(direct,penalty);
        Exact(direct.context()).matches(replay,"independent HP, PP, levels, storage, buckets, RNG and tape through expiry");
        parked.matches(root,"the actual branch consumes no state from its mother");
        alternate.matches(sibling->context(),"the actual replay cannot change the separately switched branch");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
    std::cout << "scenario_99204 effect 1207 passed" << std::endl;
}
