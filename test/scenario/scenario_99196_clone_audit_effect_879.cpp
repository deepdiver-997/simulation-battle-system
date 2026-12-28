// Effect 879: real 19242 [879] heals to maximum only after a real
// successful round break, not simply after a hit with missing HP.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kHp = 4000;
constexpr int kMove = 19242, kWindow = 25587, kAttack = 10037;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kAttack, kAttack, kAttack, kAttack}, 200, 100, kHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {kWindow, kAttack, kAttack, kAttack, kAttack}, 100, 250, 4500);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kWindow, kAttack, kAttack, kAttack, kAttack}, 90, 250, 4500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool window(const BattleContext& ctx) {
    const auto& round_end = ctx.skills_effects.at(State::BATTLE_ROUND_END, kFoe);
    return std::ranges::any_of(round_end, [&](const auto& entry) {
        const auto& n = entry.second;
        return n.getEffectId() == 922 && n.source_id_ == 922 && n.valid_id_ == ctx.round_effect_valid_id[kFoe] && !n.isExpired(ctx.roundCount);
    });
}

void foe_turn(auto& fight, Action action, int slot = 0) {
    submit(fight, kOwner, Action::Skip);
    submit(fight, kFoe, action, slot);
    fresh_decision(fight.context());
}

void wound(auto& fight) {
    const int hp = pet(fight.context(), kOwner).hp(), pp = pet(fight.context(), kFoe).skills[1].pp;
    foe_turn(fight, Action::SelectSkill, 1);
    CHECK(pet(fight.context(), kOwner).hp() < hp && pet(fight.context(), kFoe).skills[1].pp == pp - 1,
          "the original complete attack left genuinely missing HP");
}

void open(auto& fight, bool live) {
    const auto& ctx = fight.context();
    const int pp = pet(ctx, kFoe).skills[0].pp;
    foe_turn(fight, live ? Action::SelectSkill : Action::Skip);
    CHECK_EQ(pet(ctx, kFoe).skills[0].pp, pp - int(live), "real opening move cost was not injected");
    CHECK_EQ(window(ctx), live, "only the complete original carrier actually creates the round-end feedback window");
}

int cast(auto& fight, bool breaks) {
    const auto& ctx = fight.context();
    const int hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp(), pp = pet(ctx, kOwner).skills[0].pp;
    const int epoch = ctx.round_effect_valid_id[kFoe];
    const auto from = ctx.tape_.samples().size();
    CHECK(hp < kHp && window(ctx) == breaks, "real damage and actual target window establish the intended break gate");
    submit(fight, kOwner, Action::SelectSkill);
    submit(fight, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK(pet(ctx, kFoe).hp() < foe_hp && pet(ctx, kOwner).skills[0].pp == pp - 1,
          "the whole real attack lands and costs PP regardless of break success");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe;
    }), int(breaks), "only the original successful break emits a real break event");
    CHECK(!window(ctx) && ctx.round_effect_valid_id[kFoe] == epoch + int(breaks), "genuine epoch invalidation distinguishes a successful break from no window");
    const int healed = breaks ? kHp - hp : 0;
    CHECK_EQ(pet(ctx, kOwner).hp(), hp + healed, "actual owner HP fills to maximum only on a successful break");
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner], healed, "the true healed HP amount is retained by the original ledger");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == healed;
    }), int(breaks), "a failed break does not manufacture a heal event");
    return healed;
}

int prepare(Source& source, bool live) {
    const auto& move = pet(source.context(), kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Special && move.power == 80 && move.accuracy == 100 &&
              !move.must_hit && move.priority == 3 && move.maxPP == 5 && move.carryEffects.empty(), "whole real 19242 is unchanged");
    check_native(move, 879, {});
    wound(source);
    open(source, live);
    return cast(source, live);
}

void test_break_heal() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u), plain(fixture(), 1234u);
    const int none = prepare(plain, false), healed = prepare(mother, true), straight = prepare(direct, true);
    CHECK(none == 0 && healed == straight && healed > 0, "the live window makes a real nondefault heal distinct from an otherwise similar hit");
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent complete actual attacks reach the same post-break legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay, kOwner).hp(), kHp, "879 clone materialized the actual post-break restored HP");
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], healed, "the genuine nonzero heal ledger was also copied");
    parked.matches(replay, "exact HP, PP and invalidated bucket state agree before any replay input");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    foe_turn(*sibling, Action::ChoosePet, 1);
    wound(*sibling);
    const int not_healed = cast(*sibling, false);
    CHECK(other.on_stage[kFoe] == 1 && not_healed == 0 && pet(other, kOwner).hp() < kHp,
          "an actual unboosted replacement leaves its separate enemy unable to trigger break healing");
    parked.matches(root, "the alternate target did not affect source HP");
    parked.matches(replay, "the alternate target did not advance replay");
    const Checkpoint switched(other);
    const auto paired = [&](auto apply) {
        const Checkpoint prior(direct.context());
        apply(*fork);
        prior.matches(direct.context(), "replay did not advance independent straight play");
        parked.matches(root, "new window and damage do not affect the original already broken window");
        switched.matches(other, "the independently chosen reserve stays unchanged");
        apply(direct);
        Checkpoint(direct.context()).matches(replay, "matching actual stages, HP, PP, raw buckets, RNG and tape");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    };
    paired([](auto& f) { wound(f); });
    paired([](auto& f) { cast(f, false); });
    paired([](auto& f) { open(f, true); });
    paired([](auto& f) { cast(f, true); });
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_break_heal();
}
