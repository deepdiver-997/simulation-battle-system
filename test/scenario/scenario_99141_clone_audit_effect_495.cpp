// Effect 495: full 14327 [495:2,20] rolls only in its own cast-round
// AFTER_ACTION, after red damage. Full 32129 [1138:50,6,100,2] supplies
// real Burn via its no-break fallback. Both physical bridge nodes survive
// into the clone decision, but the old payloads are inert, not live windows.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kLead = 0, kReserve = 1;
constexpr int kKillSlot = 0, kBurnSlot = 1, kBasicSlot = 2;
constexpr int kEffect = 495, kKill = 14327, kBurnMove = 32129, kBasic = 10037;
constexpr int kBurn = static_cast<int>(AbnormalStatusId::Burn);
constexpr int kFear = static_cast<int>(AbnormalStatusId::Fear);
constexpr int kChance = 20, kHp = 4000, kReserveHp = 4200;
constexpr auto kFirstFlush = State::BATTLE_FIRST_AFTER_ACTION;
constexpr auto kSecondFlush = State::BATTLE_SECOND_AFTER_ACTION;
constexpr uint64_t kBridgeKey = (uint64_t{kEffect} << 32) | kEffect;

std::array<SeerRobot, 2> fixture(bool second) {
    constexpr std::array moves{kKill, kBurnMove, kBasic, kBasic, kBasic};
    const auto owner = scenario::make_pet(1, "audit caster", moves, second ? 90 : 200, 100, kHp);
    const auto foe = scenario::make_pet(2, "audit target", moves, 100, 90, kHp);
    const auto reserve = scenario::make_pet(3, "audit reserve", moves, 80, 80, kReserveHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& slot(const BattleContext& ctx, int side, int index) { return ctx.seerRobot[side].elfPets[index]; }
const ElfPet& pet(const BattleContext& ctx, int side) { return slot(ctx, side, ctx.on_stage[side]); }

struct Roll {
    ChancePoint point;
    int outcome;
    State frame;
    int hp;
};

struct Samples final : ChanceResolver {
    const BattleContext& ctx;
    std::vector<Roll> rolls;
    explicit Samples(const BattleContext& battle) : ctx(battle) {}
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "495 must use the natural RNG stream, not the observer to choose an outcome");
        return 0;
    }
    void record_sample(const ChancePoint& point, int outcome) override {
        if (point.kind == ChanceSiteKind::NativeSkill && point.rule_id == kEffect) {
            rolls.push_back({point, outcome, ctx.currentState, pet(ctx, point.target).hp()});
        }
    }
};

std::vector<Roll> play(auto& battle, int move, Action foe, int foe_index) {
    auto& ctx = battle.context();
    fresh_decision(ctx);
    Samples samples(ctx);
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    submit(battle, kOwner, Action::SelectSkill, move);
    submit(battle, kFoe, foe, foe_index);
    ctx.binary_chance_replay.reset();
    return samples.rolls;
}

void check_bridges(const BattleContext& ctx, int owner, int cast, EffectFn fn) {
    for (const auto timing : {kFirstFlush, kSecondFlush}) {
        const auto& nodes = ctx.skills_effects.at(timing, owner);
        const auto it = nodes.find(kBridgeKey);
        CHECK(it != nodes.end(), "495 lost the original owner bridge node at AFTER_ACTION " << static_cast<int>(timing));
        CHECK_EQ(std::ranges::count_if(nodes, [](const auto& entry) { return entry.second.getEffectId() == kEffect; }),
                 1, "same-source arming refreshes the real node rather than accumulating another one");
        const auto& n = it->second;
        const auto& e = *n.getEffect();
        CHECK(n.getTriggerState() == timing && n.owner() == owner && n.source_id_ == kEffect &&
                  n.scope_ == EffectScope::ON_STAGE && n.valid_id_ == ctx.round_effect_valid_id[owner] &&
                  n.getRegisteredRound() == cast && n.getDurationRounds() == -1 && n.kind_ == EffectKind::GENERIC &&
                  !n.once_ && !n.isRoundEffect() && !n.isActionOneShot() && !n.isExpired(ctx.roundCount),
              "the mirrored bridge is physically retained and inert by its cast-round guard, not expiry");
        CHECK(e.id == kEffect && e.logic == fn && e.priority == 0 && e.owner == owner && e.left_round == -1 &&
                  EffectFactory::is_clone_audited(e) && !e.args.extra &&
                  e.args.owned_int_args == (std::vector{owner, 1 - owner, kBurn, kChance, cast}) &&
                  e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5},
              "the tagged continuation owns the exact original owner, target, status, chance and arming round");
    }
    CHECK(!ctx.has_round_effects(owner), "physical bridge nodes are not breakable round effects");
}

std::vector<BattleEvent> events(const BattleContext& ctx, std::size_t start, auto pred) {
    std::vector<BattleEvent> result;
    for (std::size_t i = start; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& event : ctx.tape_.samples()[i].events) {
            if (pred(event)) result.push_back(event);
        }
    }
    return result;
}

bool lethal(const BattleEvent& e) { return e.type == EventType::EVENT_HP_TO_ZERO || e.type == EventType::EVENT_DEATH; }

bool red_hit(const BattleEvent& e) {
    return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
           e.damage_kind == static_cast<int>(DamageKind::NORMAL);
}

void burns_at(const BattleContext& ctx, int end) {
    CHECK_EQ(ctx.abnormal_status_end_round[kFoe][kBurn], end, "495 did not retain the exact original target Burn timer");
    CHECK(ctx.has_active_abnormal_status(kFoe, kBurn) == (end > ctx.roundCount), "Burn is live only until its end round");
}

EffectFn prepare(Source& source) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[kKillSlot];
    const auto fn = check_native(move, kEffect, {kBurn, kChance}).logic;
    CHECK(move.id == kKill && move.type == SkillType::Physical && move.power == 150 && move.accuracy == 95 &&
              move.priority == 0 && move.pp == 5 && !move.must_hit && move.carryEffects.empty() &&
              move.effectBranches().size() == 1,
          "14327 is the complete unchanged DB attack, not a sliced or odds-adjusted fixture");
    check_native(pet(ctx, kFoe).skills[kKillSlot], kEffect, {kBurn, kChance});
    for (int side : {kOwner, kFoe}) {
        const auto& burn = pet(ctx, side).skills[kBurnSlot];
        check_native(burn, 1138, {50, kFear, 100, kBurn});
        CHECK(burn.id == kBurnMove && burn.type == SkillType::Physical && burn.power == 85 && burn.accuracy == 95 &&
                  burn.priority == 3 && burn.pp == 20 && !burn.must_hit && burn.carryEffects.empty() &&
                  burn.effectBranches().size() == 1,
              "32129 is the full unchanged 1138 carrier with its genuine guaranteed fallback");
    }
    const int opening = ctx.roundCount;
    burns_at(ctx, 0);
    CHECK(play(source, kKillSlot, Action::SelectSkill, kKillSlot).empty(), "neither unburned target opens a 495 roll");
    CHECK_EQ(ctx.roundCount, opening + 1, "opening mirrored real hits complete one round");
    for (int owner : {kOwner, kFoe}) {
        CHECK(pet(ctx, owner).skills[kKillSlot].pp == 4 && pet(ctx, owner).hp() > 0 && pet(ctx, owner).hp() < kHp,
              "both genuine opening 14327 attacks landed red damage and spent PP");
        check_bridges(ctx, owner, opening, fn);
    }

    const auto start = ctx.tape_.samples().size();
    const int hp = pet(ctx, kFoe).hp();
    CHECK(play(source, kBurnSlot, Action::SelectSkill, kBasicSlot).empty(),
          "a fresh real Burn does not wake the old 495 nodes during the ordinary second-round actions");
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, opening + 2, "the decision is reached through normal input processing");
    burns_at(ctx, opening + 3);
    const auto applied = events(ctx, start, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED || e.type == EventType::EVENT_BREAK;
    });
    const auto red = events(ctx, start, red_hit);
    CHECK(applied.size() == 1 && applied.front().type == EventType::EVENT_ANOMALY_APPLIED &&
              applied.front().actor == kOwner && applied.front().target == kFoe && applied.front().amount == kBurn &&
              red.size() == 1 && red.front().amount > 0 && pet(ctx, kFoe).hp() == hp - red.front().amount - kHp / 8 &&
              pet(ctx, kOwner).skills[kBurnSlot].pp == 19 && events(ctx, start, lethal).empty(),
          "real no-break 1138 applied Burn and dealt red damage; the burnt target ticked and survived");
    for (int owner : {kOwner, kFoe}) check_bridges(ctx, owner, opening, fn);
    return fn;
}

void knockout(auto& battle, bool second, EffectFn fn, int end) {
    const auto& ctx = battle.context();
    burns_at(ctx, end);
    const int turn = ctx.roundCount;
    const int hp = pet(ctx, kFoe).hp();
    const int foe_move = second ? kBurnSlot : kBasicSlot;
    const int foe_pp = pet(ctx, kFoe).skills[foe_move].pp;
    const auto start = ctx.tape_.samples().size();
    const auto rolls = play(battle, kKillSlot, Action::SelectSkill, foe_move);
    CHECK_EQ(rolls.size(), 1u, "only the current caster's current-round bridge rolls, not its mirror or the other owner's old bridge");
    const auto& [point, outcome, frame, hp_at_roll] = rolls.front();
    CHECK(point.round == turn && point.actor == kOwner && point.target == kFoe && point.subsite_id == 0 &&
              point.options == (std::vector<ChanceOption>{{1, kChance}, {0, 100 - kChance}}) &&
              point.draw == ChanceDraw::LegacyModulo && outcome == 1 && frame == (second ? kSecondFlush : kFirstFlush),
          "the actual cast samples the original 20-percent gate and naturally succeeds in its own AFTER_ACTION frame");
    const auto chain = events(ctx, start, [](const BattleEvent& e) { return red_hit(e) || lethal(e); });
    CHECK(chain.size() == 3 && red_hit(chain[0]) && chain[0].amount > 0 &&
              chain[0].state == static_cast<int>(second ? State::BATTLE_SECOND_ATTACK_DAMAGE : State::BATTLE_FIRST_ATTACK_DAMAGE) &&
              hp_at_roll == hp - (second ? kHp / 8 : 0) - chain[0].amount && hp_at_roll > 0 &&
              chain[1].type == EventType::EVENT_HP_TO_ZERO && !chain[1].blocked && chain[1].actor == kOwner &&
              chain[1].target == kFoe && chain[1].state == static_cast<int>(frame) && chain[1].amount == hp_at_roll &&
              chain[2].type == EventType::EVENT_DEATH && chain[2].actor == kOwner && chain[2].target == kFoe &&
              chain[2].slot == kLead && chain[2].state == static_cast<int>(second ? State::BATTLE_SECOND_MOVER_DEATH : State::BATTLE_FIRST_MOVER_DEATH),
          "red damage leaves the target alive, then 495 zeros the exact remainder and the engine registers one attributed knockout");
    CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && !ctx.finish_flag &&
              pet(ctx, kOwner).skills[kKillSlot].pp == 3 && pet(ctx, kFoe).skills[foe_move].pp == foe_pp - int(second) &&
              ctx.on_stage[kFoe] == kLead && pet(ctx, kFoe).hp() == 0 && ctx.is_death_registered(kFoe, kLead) &&
              slot(ctx, kFoe, kReserve).hp() == kReserveHp,
          "the real knockout is paused for legal replacement; only a target that already moved spends PP");
    check_bridges(ctx, kOwner, turn, fn);
    check_bridges(ctx, kFoe, turn - 2, fn);
}

void replace_and_follow(auto& battle) {
    const auto& ctx = battle.context();
    const auto before = ctx.tape_.samples().size();
    submit(battle, kFoe, Action::ChoosePet, kReserve);
    fresh_decision(ctx);
    burns_at(ctx, 0);
    CHECK(ctx.on_stage[kFoe] == kReserve && pet(ctx, kFoe).hp() == kReserveHp &&
              slot(ctx, kFoe, kLead).hp() == 0 && ctx.is_death_registered(kFoe, kLead),
          "replacement leaves the actual defeated roster slot down and the new target healthy");
    CHECK_EQ(count_events(ctx, before, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ENTER_STAGE && e.actor == kFoe && e.switch_cause == static_cast<int>(SwitchCause::DEATH);
    }), 1, "the replacement is a genuine death switch, not a voluntary swap");
    CHECK(play(battle, kBasicSlot, Action::Skip, 0).empty(), "the retained same-round-only bridges are now inert again");
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() > 0 && pet(ctx, kFoe).hp() < kReserveHp && events(ctx, before, lethal).empty(),
          "a real subsequent ordinary hit affects only the replacement and never repeats the knockout");
}

void compare(const BattleContext& expected, const BattleContext& actual, const char* label) {
    Checkpoint(expected).matches(actual, label);
    CHECK(expected.abnormal_status_end_round == actual.abnormal_status_end_round, label);
    CHECK_EQ(actual.rng().draw_count(), expected.rng().draw_count(), label);
}

void test(bool second, unsigned seed) {
    Source mother(fixture(second), seed);
    Source direct(fixture(second), seed);
    const auto fn = prepare(mother);
    CHECK(prepare(direct) == fn, "the independent FSM opened the same actual state with the same seed");
    const auto& root = mother.context();
    const int arm_round = root.roundCount - 2;
    const int burn_end = root.roundCount + 1;
    compare(root, direct.context(), "real Burn, physical bridges, tape and RNG match at the decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_bridges(replay, kOwner, arm_round, fn);
    check_bridges(replay, kFoe, arm_round, fn);
    burns_at(replay, burn_end);
    compare(root, replay, "the clone retained the earned Burn and both sides' inert bridge nodes");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto before = other.tape_.samples().size();
    CHECK(play(*sibling, kKillSlot, Action::ChoosePet, kReserve).empty(),
          "the same real cast gets no 495 roll against an unburned replacement");
    fresh_decision(other);
    burns_at(other, 0);
    CHECK(other.on_stage[kFoe] == kReserve && pet(other, kFoe).hp() > 0 && pet(other, kFoe).hp() < kReserveHp &&
              slot(other, kFoe, kLead).hp() == pet(root, kFoe).hp() && events(other, before, lethal).empty(),
          "only the real voluntary replacement took damage, not the original burned target");
    check_bridges(other, kOwner, root.roundCount, fn);
    for (auto timing : {kFirstFlush, kSecondFlush}) {
        CHECK(other.skills_effects.at(timing, kFoe).count(kBridgeKey) == 0,
              "switch invalidates and cleans up only the outgoing owner's original bridge nodes");
    }
    compare(root, replay, "the separate switch did not advance replay");
    compare(root, direct.context(), "the separate switch did not advance direct play");
    check_bridges(root, kOwner, arm_round, fn);
    check_bridges(root, kFoe, arm_round, fn);
    burns_at(root, burn_end);
    const Checkpoint parked(root), switched(other);

    knockout(*fork, second, fn, burn_end);
    compare(root, direct.context(), "the cloned knockout did not advance the independent control");
    knockout(direct, second, fn, burn_end);
    compare(direct.context(), replay, "actual same-seed knockout matches at legal death replacement input");
    std::string error;
    auto from_death = fork->clone(error);
    CHECK(from_death, "the genuine death-replacement decision admits cloning: " << error);
    const auto& death_replay = from_death->context();
    compare(replay, death_replay, "the actual dead roster slot and pending replacement were copied");
    replace_and_follow(*from_death);
    replace_and_follow(direct);
    compare(direct.context(), death_replay, "the real replacement and ordinary followup agree in direct and cloned FSMs");
    CHECK(replay.currentState == State::CHOOSE_AFTER_DEATH && replay.is_death_registered(kFoe, kLead) &&
              replay.on_stage[kFoe] == kLead && pet(replay, kFoe).hp() == 0,
          "continuing the death clone did not consume the original forced replacement");
    parked.matches(root, "knockout and followup leave the mother parked with the live original Burn");
    burns_at(root, burn_end);
    switched.matches(other, "the separate voluntary replacement remained independent of the knockout and forced replacement");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test(false, 1u);
    test(true, 7u);
}
