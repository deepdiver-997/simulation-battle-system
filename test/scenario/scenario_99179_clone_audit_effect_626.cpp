// 626: full authentic 37453 [626:3,1] and 19569 [626:2,1]. Observe the
// engine's natural accuracy and shrinking draw ranges, then reconcile the
// ordered native stat events and HP. Clone only after the real cast landed.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kEffect = 626, kThree = 37453, kTwo = 19569, kBasic = 10629;
constexpr int kSpAttack = static_cast<int>(NumericalPropertyIndex::SPECIAL_ATTACK);
constexpr unsigned kSeed = 1237u;
using Stages = std::array<int, BattleContext::kAbilityLevelSlotCount>;
static_assert(Stages{}.size() == 6);

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit owner", {kThree, kTwo, kBasic, kBasic, kBasic}, 200, 220, 5000);
    const auto same_stats = scenario::make_pet(2, "audit owner reserve", {kThree, kTwo, kBasic, kBasic, kBasic}, 200, 220, 5000);
    const auto foe = scenario::make_pet(3, "audit foe", {kBasic, kBasic, kBasic, kBasic, kBasic}, 100, 180, 6500);
    const auto reserve = scenario::make_pet(4, "audit foe reserve", {kBasic, kBasic, kBasic, kBasic, kBasic}, 90, 180, 6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, same_stats, empty, empty, empty, empty}), SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(), ctx.rng().draw_count()}; }

Stages stages(const BattleContext& ctx, int side = kOwner) {
    Stages result{};
    std::copy_n(ctx.ability_levels[side], result.size(), result.begin());
    return result;
}

void check_views(const BattleContext& ctx) {
    for (int side = 0; side < 2; ++side) {
        const auto expected = stages(ctx, side);
        CHECK(std::ranges::equal(expected, ctx.ws.view_levels[side]), "views equal the real authoritative stages");
    }
}

struct Samples final : ChanceResolver {
    std::vector<ChancePick> ordered;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false, "626's passive observer must not force any draw");
        return 0;
    }
    void record_sample(const ChancePoint& point, int result) override { ordered.push_back({point, result}); }
};

struct Cast {
    std::vector<int> ordered;
    Stages raised{};
    int red = 0;
    bool operator==(const Cast&) const = default;
};

void turn(auto& game, Action owner, int owner_slot, Action foe, int foe_slot = 0) {
    const int round = game.context().roundCount;
    submit(game, kOwner, owner, owner_slot);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(game.context());
    CHECK_EQ(game.context().roundCount, round + 1, "real commands completed just one round");
}

int red_hit(const BattleContext& ctx, const StateSample& damage, int hp) {
    const int red = hp - pet(ctx, kFoe).hp();
    const auto& ledger = ctx.last_landed_hit[kFoe][ctx.on_stage[kFoe]];
    CHECK(red > 0 && ctx.ws.raw_attack_damage[kOwner] == red && ledger.valid && ledger.actor == kOwner &&
          ledger.amount == red && ledger.kind == static_cast<int>(DamageKind::NORMAL) && damage.hp[kFoe] == hp - red &&
          damage.pet_slot[kFoe] == ctx.on_stage[kFoe], "actual target HP, red ledger and damage sample agree");
    const auto count = std::ranges::count_if(damage.events, [&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.amount == red &&
               e.damage_kind == static_cast<int>(DamageKind::NORMAL) && e.state == damage.state;
    });
    CHECK_EQ(count, 1, "one genuine red damage event lands after the sampled boosts");
    return red;
}

const StateSample& sample(const BattleContext& ctx, std::size_t from, int round, State timing) {
    const auto& samples = ctx.tape_.samples();
    const auto found = std::find_if(samples.begin() + from, samples.end(), [&](const auto& s) {
        return s.state == static_cast<int>(timing) && s.round == round;
    });
    CHECK(found != samples.end(), "tape has actual handler " << static_cast<int>(timing));
    return *found;
}

Cast cast(auto& game, int slot, int n, bool change_target = false) {
    auto& ctx = game.context();
    const auto before = stages(ctx);
    const auto before_foe = stages(ctx, kFoe);
    const int target = change_target ? 1 : ctx.on_stage[kFoe];
    const int old_slot = ctx.on_stage[kFoe], old_hp = pet(ctx, kFoe).hp();
    const int hp = ctx.seerRobot[kFoe].elfPets[target].hp();
    const auto& skill = pet(ctx, kOwner).skills[slot];
    const int pp = skill.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    auto rng_witness = ctx.rng();   // Independent value copy; no gameplay RNG edits or draws.
    Samples samples;
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    turn(game, Action::SelectSkill, slot, change_target ? Action::ChoosePet : Action::Skip, target);
    const auto classified = ctx.binary_chance_replay->classified_draws;
    const auto sampled = ctx.binary_chance_replay->sampled_draws;
    ctx.binary_chance_replay.reset();  // No resolver or replay frame survives to admission.
    CHECK(ctx.on_stage[kFoe] == target && skill.pp == pp - 1 && !ctx.is_second_mover(kOwner),
          "the genuine first-moving chosen attack pays PP and sees the selected active target");
    if (change_target) CHECK_EQ(ctx.seerRobot[kFoe].elfPets[old_slot].hp(), old_hp, "old target was not hit through the switch");
    CHECK(stages(ctx, kFoe) == (change_target ? Stages{} : before_foe), "626 affects the caster, never the target's stages");
    CHECK_EQ(count_events(ctx, from, [&](const auto& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == skill.id;
    }), 1, "the authentic selected move executed once");

    const bool hit = pet(ctx, kFoe).hp() < hp;
    int offset = 0;
    // At a higher accuracy stage the natural gate may be a singleton and not
    // invoke the observer, though the legacy accuracy draw is still consumed.
    if (!samples.ordered.empty() && samples.ordered[0].point.kind == ChanceSiteKind::Engine) {
        const auto& [p, outcome] = samples.ordered[offset++];
        CHECK(p.rule_id == static_cast<int>(EngineChanceRule::Accuracy) && p.subsite_id == 0 && p.actor == kOwner && p.target == kFoe &&
              p.state == State::BATTLE_FIRST_ON_SKILL_HIT && p.round == round && p.draw == ChanceDraw::LegacyModulo &&
              !p.range && outcome == int(hit), "the engine's real accuracy result precedes the native 626 samples");
        if (before[5] == 0) CHECK((p.options == std::vector<ChanceOption>{{1,95},{0,5}}), "unboosted natural accuracy is genuinely 95%, with a legal miss");
    } else {
        CHECK(before[5] > 0 && hit, "only a genuinely accuracy-boosted singleton can omit the observed accuracy decision");
    }
    (void)rng_witness.next();
    CHECK_EQ(samples.ordered.size(), std::size_t(offset + (hit ? n : 0)), "natural HIT draws exactly n times; a miss draws none for 626");
    CHECK_EQ(classified, static_cast<std::uint64_t>(1 + (hit ? n : 0)), "accuracy and each genuine bounded slot draw advance RNG once");
    CHECK_EQ(sampled, static_cast<std::uint64_t>(hit), "the real landed red hit takes one additional variance draw, never a reroll");

    Cast result;
    result.raised = before;
    std::vector<int> expected_events;
    std::array pool{0,1,2,3,4,5};
    for (int i = 0; hit && i < n; ++i) {
        const auto& [p, raw] = samples.ordered[offset + i];
        CHECK(p.kind == ChanceSiteKind::NativeSkill && p.rule_id == kEffect && p.subsite_id == 0 &&
              p.actor == kOwner && p.target == kOwner && p.round == round && p.state == State::BATTLE_FIRST_SKILL_EFFECT &&
              p.draw == ChanceDraw::LegacyModulo && p.range && p.range->low == i && p.range->high == 5 &&
              raw >= i && raw <= 5 && raw == i + rng_witness.next() % (6 - i),
              "observed bounded legacy sample is exactly the natural draw from [i,5]");
        std::swap(pool[i], pool[raw]);
        const int chosen = pool[i];
        CHECK(std::ranges::find(result.ordered, chosen) == result.ordered.end(), "the sampled slot is distinct, without replacement");
        result.ordered.push_back(chosen);
        if (result.raised[chosen] < 6) {
            ++result.raised[chosen];
            expected_events.push_back(chosen);
        }
    }
    if (hit) (void)rng_witness.next();
    CHECK(rng_witness.state() == ctx.rng().state() && rng_witness.draw_count() == ctx.rng().draw_count(),
          "no hidden extra draw, resampling, or seed change occurred");
    const auto& tape = ctx.tape_.samples();
    std::vector<int> actual_events;
    for (std::size_t i = from; i < tape.size(); ++i) {
        for (const auto& e : tape[i].events) {
            if (e.type != EventType::EVENT_STAT_CHANGED) continue;
            CHECK(e.actor == -1 && e.target == kOwner && e.stat_index >= 0 && e.stat_index < 6 &&
                  e.level_delta == 1 && e.level_after == before[e.stat_index] + 1 &&
                  e.state == int(State::BATTLE_FIRST_SKILL_EFFECT) && tape[i].state == e.state,
                  "real stat payload identifies the naturally sampled caster slot and its exact +1 at SKILL_EFFECT");
            actual_events.push_back(e.stat_index);
        }
    }
    CHECK(actual_events == expected_events && stages(ctx) == result.raised,
          "real ordered stat events and all six authoritative stages exactly follow the reconstructed draws");
    check_views(ctx);
    CHECK(ctx.plugin_storage.empty(), "626 has no saved plugin payload");
    if (hit) {
        const auto& effects = sample(ctx, from, round, State::BATTLE_FIRST_SKILL_EFFECT);
        const auto& damage = sample(ctx, from, round, State::BATTLE_FIRST_ATTACK_DAMAGE);
        CHECK(effects.seq < damage.seq && effects.hp[kFoe] == hp && std::ranges::equal(result.raised, effects.levels[kOwner]) &&
              std::ranges::equal(result.raised, damage.levels[kOwner]), "sampled boosts are already in the authoritative view before the red damage lands");
        result.red = red_hit(ctx, damage, hp);
    } else {
        CHECK_EQ(count_events(ctx, from, [](const auto& e) { return e.type == EventType::EVENT_SKILL_INVALID && e.actor == kOwner; }),
                 1, "the genuine miss consumed PP without raising a stage or landing red damage");
    }
    std::cout << "626: " << skill.id << " round " << round << " ordered slots";
    for (int slot_id : result.ordered) std::cout << ' ' << slot_id;
    std::cout << "; red " << result.red << std::endl;
    return result;
}

void check_carriers(const BattleContext& ctx) {
    const auto check = [&](int slot, int id, int n, int power, int pp) {
        const auto& move = pet(ctx, kOwner).skills[slot];
        const auto& e = check_native(move, kEffect, {n, 1});
        const auto& select = move.selection_effects();
        CHECK((move.id == id && move.type == SkillType::Special && move.power == power &&
               move.accuracy == 95 && !move.must_hit && move.priority == 0 && move.maxPP == pp && move.pp == pp &&
               move.critical_strike_rate == 0.0f && move.effectBranches().size() == 1 && move.carryEffects.empty() &&
               e.args.owned_int_args == std::vector{kOwner, kFoe, n, 1} && e.args.vec_count == 0 &&
               select.size() == 1 && select[0].registerState == State::BATTLE_FIRST_MOVE_RIGHT && Skills::is_base_priority_effect(select[0].effect)),
              "full natural DB carrier including native hit clause and assembled base-priority node");
    };
    check(0, kThree, 3, 50, 10);
    check(1, kTwo, 2, 140, 5);
}

int plain(auto& game) {
    const auto& ctx = game.context();
    const auto before = stages(ctx);
    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx, kFoe).hp(), round = ctx.roundCount;
    const auto& attack = pet(ctx, kOwner).skills[2];
    const int pp = attack.pp;
    CHECK(attack.id == kBasic && attack.type == SkillType::Special && attack.must_hit && attack.effectBranches().empty(),
          "use a genuine plain special attack with no additional effect");
    turn(game, Action::SelectSkill, 2, Action::Skip);
    CHECK(attack.pp == pp - 1 && stages(ctx) == before, "ordinary special attack pays PP without altering the sampled buffs");
    check_views(ctx);
    return red_hit(ctx, sample(ctx, from, round, State::BATTLE_FIRST_ATTACK_DAMAGE), hp);
}

void same(const BattleContext& want, const BattleContext& got, const char* label) {
    Checkpoint(want).matches(got, label);
    CHECK(cursor(want) == cursor(got) && want.abnormal_status_end_round == got.abnormal_status_end_round,
          label << ": raw timers and exact RNG draw count");
    check_views(got);
}

void test() {
    Source mother(fixture(), kSeed), straight(fixture(), kSeed);
    check_carriers(mother.context());
    check_carriers(straight.context());
    const auto opening = cast(mother, 0, 3);
    CHECK(opening.ordered.size() == 3 && opening.raised[kSpAttack] == 1 && opening.red > 0,
          "the seed naturally samples three distinct boosts, including special Attack for the plain-damage control");
    CHECK(cast(straight, 0, 3) == opening, "the independent straight opening matches actual slot order, stages and damage");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    same(root, straight.context(), "separate real games agree at the authentic post-HIT decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    std::cout << "626: genuine sampled stages admitted" << std::endl;
    CHECK(stages(replay) == opening.raised, "626 clone retained the exact naturally sampled opening stages");
    same(root, replay, "cloned nondefault stages, HP, PP, buckets, RNG and tape match");

    auto target = mother.clone();
    const auto& other = target->context();
    const auto changed = cast(*target, 1, 2, true);
    CHECK(other.on_stage[kFoe] == 1 && changed.ordered.size() == 2 && changed.red > 0,
          "genuine alternative foe target and complete n=2 carrier both participate");
    const Checkpoint switched_target(other);
    parked.matches(root, "changing target did not advance the root");
    parked.matches(replay, "the other target did not consume replay's draws or stages");

    auto clean = mother.clone();
    turn(*clean, Action::ChoosePet, 1, Action::Skip);
    CHECK(clean->context().on_stage[kOwner] == 1 && stages(clean->context()) == Stages{},
          "a genuine switch resets the sampled stages on that branch only");
    check_views(clean->context());
    const auto pair_turn = [&](auto advance, const char* label) {
        const Checkpoint before(straight.context());
        const auto result = advance(*fork);
        before.matches(straight.context(), "replay cannot advance straight inputs, drops or draws");
        CHECK(advance(straight) == result, "separate real actions have identical results");
        same(straight.context(), replay, label);
        parked.matches(root, "advancing replay cannot mutate the parked source");
        switched_target.matches(other, "advancing replay cannot mutate the alternate target");
        return result;
    };
    pair_turn([](auto& game) {
        turn(game, Action::Skip, 0, Action::Skip);
        return stages(game.context());
    }, "real idle round retains the sampled boosts");
    CHECK(cursor(replay) == cursor(clean->context()), "idle and legal owner switch introduce no extra draws before the plain comparison");
    const int reset = plain(*clean);
    const int boosted = pair_turn([](auto& game) { return plain(game); }, "plain real damage uses the copied special Attack stage");
    CHECK(boosted > reset && cursor(replay) == cursor(clean->context()),
          "identical real attack, base stats, target and variance: only the branch retaining sampled boosts deals more damage");
    std::cout << "626: same-variance plain red " << boosted << " retained vs " << reset << " after switch" << std::endl;
    const Checkpoint switched_owner(clean->context());
    for (int slot : {1, 0}) {
        const auto evidence = pair_turn([=](auto& game) { return cast(game, slot, slot == 0 ? 3 : 2); },
                                        "same-seed continuation matches natural sample/event order and actual red damage");
        CHECK(evidence.red > 0 && !evidence.ordered.empty(), "paired continuation really lands and samples again");
        switched_owner.matches(clean->context(), "paired rerolls did not alter the owner-switch branch");
    }
}

void test_miss() {
    Source miss(fixture(), 14u);
    check_carriers(miss.context());
    const auto observed = cast(miss, 0, 3);
    CHECK(observed.red == 0 && observed.ordered.empty() && observed.raised == Stages{},
          "a separate seed's genuine 95% accuracy miss never samples or raises an ability");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
    test_miss();
}
