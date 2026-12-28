// Effect 942: original 30014 [942,679] drains one third of maximum HP
// after successfully breaking a genuine round window, and keeps its heal seal.
#include "clone_audit_harness.h"

#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 30014, kWindow = 28469, kBasic = 10037;
constexpr int kMax = 3300, kDrain = kMax / 3;

std::array<SeerRobot, 2> fixture() {
    auto owner = scenario::make_pet(1, "audit fixture", {kMove, kBasic, kBasic, kBasic, kBasic}, 200, 100, 4300);
    owner.hp() = 900;
    const auto foe = scenario::make_pet(2, "audit fixture", {kWindow, kBasic, kBasic, kBasic, kBasic}, 100, 100, kMax);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kWindow, kBasic, kBasic, kBasic, kBasic}, 80, 100, kMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool window(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.skills_effects.at(State::BATTLE_FIRST_MOVE_RIGHT, kFoe), [&](const auto& item) {
        const auto& n = item.second;
        return n.getEffectId() == 843 && n.isRoundEffect() && !n.isExpired(ctx.roundCount) &&
               n.valid_id_ == ctx.round_effect_valid_id[kFoe];
    });
}

struct Hit {
    int self_hp, target_hp, pp;
    std::size_t from;
    explicit Hit(const BattleContext& ctx)
        : self_hp(pet(ctx, kOwner).hp()), target_hp(pet(ctx, kFoe).hp()), pp(pet(ctx, kOwner).skills[0].pp),
          from(ctx.tape_.samples().size()) {}
};

void check_hit(const BattleContext& ctx, const Hit& before, bool broke) {
    fresh_decision(ctx);
    int red = 0, fixed = 0, restored = 0, breaks = 0;
    for (std::size_t i = before.from; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& ev : ctx.tape_.samples()[i].events) {
            if (ev.actor == kOwner && ev.target == kFoe) {
                if (ev.type == EventType::EVENT_BREAK) ++breaks;
                if (ev.type == EventType::EVENT_TAKE_DAMAGE && ev.damage_kind == static_cast<int>(DamageKind::NORMAL)) red += ev.amount;
                if (ev.type == EventType::EVENT_TAKE_DAMAGE && ev.damage_kind == static_cast<int>(DamageKind::FIXED)) fixed += ev.amount;
            }
            if (ev.type == EventType::EVENT_HEAL_RESTORED && ev.target == kOwner) restored += ev.amount;
        }
    }
    const int drain = broke ? kDrain : 0;
    CHECK(red > 0 && pet(ctx, kOwner).skills[0].pp == before.pp - 1, "the genuine 942+679 attack landed and spent PP");
    CHECK(breaks == int(broke) && !window(ctx), "only a live genuine window grants the break");
    CHECK(fixed == drain && restored == drain && ctx.ws.last_heal_amount[kOwner] == drain,
          "942 drains exactly one-third of the target's maximum HP after a successful break only");
    CHECK(pet(ctx, kOwner).hp() == before.self_hp + drain && pet(ctx, kFoe).hp() == before.target_hp - red - drain,
          "actual HP reconciles the independent red, fixed and restoration amounts");
}

void prepare(Source& source) {
    auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto hit = move.effectBranches().find(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Special && move.priority == 3 && move.accuracy == 100 &&
              hit != move.effectBranches().end() && hit->second.size() == 2, "use the original full two-clause DB carrier");
    const auto& drain = hit->second[0].effect;
    const auto& seal = hit->second[1].effect;
    CHECK((drain.id == 942 && seal.id == 679 && drain.args.owned_int_args == std::vector{kOwner, kFoe, 3} &&
           seal.args.owned_int_args == std::vector{kOwner, kFoe, 2} && EffectFactory::is_clone_audited(drain) &&
           EffectFactory::is_clone_audited(seal) && !drain.args.extra && !seal.args.extra), "both actual original effects are present and audited");
    check_native(pet(ctx, kFoe).skills[0], 843, {4, 2});
    submit(source, kOwner, Action::Skip);
    submit(source, kFoe, Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(window(ctx), "the opposing skill set a true breakable window");
    const Hit before(ctx);
    submit(source, kOwner, Action::SelectSkill);
    submit(source, kFoe, Action::Skip);
    check_hit(ctx, before, true);
}

void test_drain() {
    Source mother(fixture(), 1234u);
    Source direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const Checkpoint parked(root);
    parked.matches(direct.context(), "both original duels reached the same post-break drain decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ws.last_heal_amount[kOwner], kDrain, "942 clone materialized the actual one-third break-drain restoration in ws");
    parked.matches(replay, "clone duplicates the real drain, remaining effects and tape");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling, kOwner, Action::SelectSkill);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && pet(other, kFoe).hp() < kMax &&
              other.seerRobot[kFoe].elfPets[0].hp() == pet(root, kFoe).hp() &&
              pet(other, kOwner).hp() == pet(root, kOwner).hp() && other.ws.last_heal_amount[kOwner] == 0,
          "the alternate target took the original attack but provided no break or drain");
    parked.matches(root, "the different target cannot modify the parked source");
    parked.matches(replay, "the different target did not advance the replay");
    const Checkpoint switched(other);
    const auto both = [&](Action owner, Action foe) {
        const Checkpoint control(direct.context());
        submit(*fork, kOwner, owner);
        submit(*fork, kFoe, foe);
        fresh_decision(replay);
        control.matches(direct.context(), "replay cannot advance the independent direct run");
        parked.matches(root, "post-clone draining did not modify the parked source");
        switched.matches(other, "the other target remained independent");
        submit(direct, kOwner, owner);
        submit(direct, kFoe, foe);
        Checkpoint(direct.context()).matches(replay, "real HP, PP, stages, epochs, buckets, RNG and tape match");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw status timers agree");
    };
    const Hit no_window(replay);
    both(Action::SelectSkill, Action::Skip);
    check_hit(replay, no_window, false);
    both(Action::Skip, Action::SelectSkill);
    CHECK(window(replay), "the genuine opponent re-established its window");
    const Hit again(replay);
    both(Action::SelectSkill, Action::Skip);
    check_hit(replay, again, true);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_drain();
}
