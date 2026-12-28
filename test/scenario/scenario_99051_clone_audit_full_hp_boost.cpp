// Effect 893: SQLite 25072 has the complete native HIT chain [893,191,843]
// and args [1 | 4 | 2,1]. Scenario_072 A1 establishes the full-HP gate.
// Compare exact max HP with max-1, then replay full-at-cast and wounded-at-cast
// rounds without removing either companion effect or forcing battle HP.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0;
constexpr int kFoe = 1;
constexpr int kMove = 25072;
constexpr int kAttack = 10037;
constexpr int kHp = 1600;
constexpr int kSlots = BattleContext::kAbilityLevelSlotCount;
constexpr unsigned int kSeed = 1234u;
constexpr State kSkill = State::BATTLE_FIRST_SKILL_EFFECT;
constexpr State kPriority = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot, 2> fixture(int initial_hp) {
    auto owner = scenario::make_pet(1, "audit caster", {kMove, kAttack, kAttack, kAttack, kAttack}, 220, 100, kHp);
    owner.hp() = initial_hp;
    const auto reserve = scenario::make_pet(2, "audit reserve", {kAttack, kAttack, kAttack, kAttack, kAttack}, 150, 85, kHp);
    const auto foe = scenario::make_pet(3, "audit opponent", {kAttack, kAttack, kAttack, kAttack, kAttack}, 100, 120, kHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& active_pet(const BattleContext& ctx, int side) {
    return ctx.seerRobot[side].elfPets[ctx.on_stage[side]];
}

void check_carrier(const Skills& move) {
    const auto& branches = move.effectBranches();
    const auto hit = branches.find(SkillExecResult::HIT);
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && move.must_hit &&
              move.power == 0 && move.maxPP == 5 && move.carryEffects.empty() &&
              branches.size() == 1 && hit != branches.end() && hit->second.size() == 3,
          "use the whole unmodified 25072 carrier and all three native HIT clauses");
    const auto clause = [&](int i, int id, std::initializer_list<int> payload) {
        const auto& node = hit->second[i];
        const auto& e = node.effect;
        const auto& ints = e.args.owned_int_args;
        CHECK(node.registerState == kSkill && e.id == id && e.left_round == 0 &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e) && !e.args.extra &&
                  ints.size() == payload.size() + 2 && std::equal(payload.begin(), payload.end(), ints.begin() + 2),
              "keep audited native clause and exact original arguments for " << id);
    };
    clause(0, 893, {1});
    clause(1, 191, {4});
    clause(2, 843, {2, 1});
}

void check_levels(const BattleContext& ctx, int level) {
    for (int stat = 0; stat < kSlots; ++stat) {
        CHECK_EQ(ctx.ability_levels[kOwner][stat], level, "authoritative caster stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kOwner][stat], level, "caster stage view in slot " << stat);
        CHECK_EQ(ctx.ability_levels[kFoe][stat], 0, "opponent stage in slot " << stat);
        CHECK_EQ(ctx.ws.view_levels[kFoe][stat], 0, "opponent stage view in slot " << stat);
    }
}

bool has_priority(const BattleContext& ctx, int round) {
    const auto& nodes = ctx.skills_effects.at(kPriority, kOwner);
    return std::ranges::any_of(nodes, [&](const auto& entry) {
        const auto& n = entry.second;
        return n.getEffectId() == 843 && n.isRoundEffect() && !n.isActionOneShot() &&
               n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.isExpired(ctx.roundCount) &&
               n.getRegisteredRound() == round + 1 && n.getDurationRounds() == 2;
    });
}

void check_companions(const BattleContext& ctx, int cast_round) {
    CHECK(has_priority(ctx, cast_round), "the companion 843 is registered for the next two rounds");
    CHECK(ctx.rule_center_.has_reflect(kOwner), "the companion 191 reflect window is present");
    CHECK(std::ranges::any_of(ctx.rule_center_.entries(), [&](const RuleTicket& t) {
        return t.source_owner == kOwner && t.target == kOwner && t.source_effect_id == 191 &&
               t.category == RuleCategory::IMMUNE && t.subtype == static_cast<int>(ImmunityType::ANOMALY) &&
               t.tier == static_cast<int>(ImmunityTier::Modern) && t.register_round == cast_round &&
               t.remaining_rounds == 4 && !ctx.rule_center_.is_expired(t, ctx.roundCount);
    }), "the companion 191 also refreshed its original Modern immunity ticket");
}

void cast(auto& battle, int before, int delta, bool foe_attacks, auto&& advance) {
    const auto& ctx = battle.context();
    const int hp = active_pet(ctx, kOwner).hp();
    const int pp = active_pet(ctx, kOwner).skills[0].pp;
    const int foe_hp = active_pet(ctx, kFoe).hp();
    const int round = ctx.roundCount;
    const auto begin = ctx.tape_.samples().size();
    check_levels(ctx, before);
    CHECK_EQ(delta, hp == kHp ? 2 : 1, "only the exact max-HP boundary belongs to the full-health case");
    advance(kOwner, Action::SelectSkill);
    advance(kFoe, foe_attacks ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "the original status cast completed one round");
    CHECK_EQ(active_pet(ctx, kOwner).skills[0].pp, pp - 1, "the real carrier spent one PP");
    CHECK_EQ(count_events(ctx, begin, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kMove && e.used_attribute;
    }), 1, "the complete original 25072 was used");
    check_levels(ctx, before + delta);
    check_companions(ctx, round);
    std::array<int, kSlots> rises{};
    int red = 0;
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            if (e.type == EventType::EVENT_STAT_CHANGED) {
                CHECK(e.target == kOwner && e.stat_index >= 0 && e.stat_index < kSlots && red == 0 &&
                          e.level_delta == delta && e.level_after == before + delta &&
                          e.state == static_cast<int>(kSkill),
                      "893 changes each caster stage by the exact delta at cast time, before the foe's attack");
                ++rises[e.stat_index];
            } else if (e.type == EventType::EVENT_TAKE_DAMAGE) {
                CHECK(e.actor == kFoe && e.target == kOwner && e.damage_kind == static_cast<int>(DamageKind::NORMAL) &&
                          e.amount > 0, "only the opponent's real attack can change HP in these rounds");
                red += e.amount;
            }
        }
    }
    for (int n : rises) CHECK_EQ(n, 1, "893 emits one correctly sized boost event for every slot, including Accuracy");
    CHECK(foe_attacks ? red > 0 : red == 0, "the real attack supplies a detectable HP deficit for the next cast");
    CHECK_EQ(active_pet(ctx, kOwner).hp(), hp - red, "the life check used the HP before any later red damage");
    CHECK_EQ(active_pet(ctx, kFoe).hp(), foe_hp, "25072 is not an attack");
}

void first_cast(Source& source, int initial_hp, int delta) {
    const auto& ctx = source.context();
    const auto& pet = active_pet(ctx, kOwner);
    CHECK_EQ(pet.hp(), initial_hp, "fixture starts on the declared HP boundary");
    CHECK_EQ(pet.numericalBase[NumericalPropertyIndex::HP], kHp, "the HP denominator is unchanged across fixture variants");
    check_carrier(pet.skills[0]);
    cast(source, 0, delta, false, [&](int side, Action action) { submit(source, side, action); });
}

void test_full_hp_boost() {
    Source near_full(fixture(kHp - 1), kSeed);
    first_cast(near_full, kHp - 1, 1);

    Source mother(fixture(kHp), kSeed);
    Source direct(fixture(kHp), kSeed);
    first_cast(mother, kHp, 2);
    first_cast(direct, kHp, 2);
    const auto& ctx = mother.context();
    const Checkpoint parked(ctx);
    parked.matches(direct.context(), "independent same-seed FSM at the full-HP cast decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][kAbilityLevelIndexHit], 2,
             "893 clone materialized the doubled Accuracy stage in ability_levels");
    check_levels(replay, 2);
    parked.matches(replay, "the fork retains the full-HP boost and both companion effects");
    const auto shown = nlohmann::json::parse(replay.getFullStateJson()).at("ruleTickets");
    CHECK(std::ranges::any_of(shown, [](const auto& e) {
        return e.at("sourceEffectId") == 191 && e.at("target") == kOwner && e.at("rounds") == 4 && e.at("expired") == false;
    }), "the clone exposes its original live 191 immunity in fullstate");

    auto sibling = mother.clone();
    submit(*sibling, kOwner, Action::ChoosePet, 1);
    submit(*sibling, kFoe, Action::Skip);
    const auto& switched = sibling->context();
    fresh_decision(switched);
    CHECK_EQ(switched.on_stage[kOwner], 1, "only the divergent branch switched out the boosted caster");
    check_levels(switched, 0);
    CHECK(switched.rule_center_.entries().empty() && !has_priority(switched, ctx.roundCount - 1),
          "switching removed the original caster's on-stage companions in the sibling only");
    parked.matches(ctx, "switching did not advance the parked mother");
    parked.matches(replay, "switching did not advance the normal replay fork");
    const Checkpoint sibling_parked(switched);

    const auto both = [&](int side, Action action) {
        const Checkpoint before(direct.context());
        submit(*fork, side, action);
        before.matches(direct.context(), "fork input did not advance the direct battle");
        submit(direct, side, action);
        Checkpoint(direct.context()).matches(replay, "independent direct battle and fork match after each input");
        parked.matches(ctx, "replay leaves the mother parked at the first +2 boost");
        sibling_parked.matches(switched, "replay leaves the switched sibling independent");
        check_levels(ctx, 2);
        check_levels(switched, 0);
    };
    cast(*fork, 2, 2, true, both);  // Starts full; the later attack wounds it.
    cast(*fork, 4, 1, false, both); // Already wounded when 893 actually executes.
    fresh_decision(direct.context());
    check_levels(direct.context(), 5);
    check_levels(replay, 5);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_full_hp_boost();
}
