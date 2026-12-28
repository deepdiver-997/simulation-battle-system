// Native 738 on complete 23998 [738,47]. The old rule is keyed to the
// watched side as defender: it nulls attacks into that side, not its own hits.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 738, kKey = 990738000;
constexpr int kMove = 23998, kAttr = 20065, kBasic = 10037;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION, kSecond = State::BATTLE_SECOND_AFTER_ACTION;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit watcher", {kMove, kBasic, kAttr, kBasic, kBasic}, 220, 150, 5000);
    const auto foe = scenario::make_pet(2, "watched target", {kAttr, kBasic, kBasic, kBasic, kBasic}, 130, 170, 5000);
    const auto reserve = scenario::make_pet(3, "watched reserve", {kAttr, kBasic, kBasic, kBasic, kBasic}, 130, 170, 5000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void turn(auto& game, Action a, int own_slot, Action b, int foe_slot = 0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game, kOwner, a, own_slot);
    submit(game, kFoe, b, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "authentic selections advance one decision");
}

const ContinuousEffect* record(const BattleContext& ctx, State timing) {
    const auto& bucket = ctx.skills_effects.at(timing, kFoe);
    const auto it = std::find_if(bucket.begin(), bucket.end(), [](const auto& pair) { return pair.second.source_id_ == kEffect; });
    return it == bucket.end() ? nullptr : &it->second;
}

const RuleTicket* ticket(const BattleContext& ctx) {
    const auto& rows = ctx.rule_center_.entries();
    const auto it = std::find_if(rows.begin(), rows.end(), [](const auto& row) { return row.source_effect_id == kEffect; });
    return it == rows.end() ? nullptr : &*it;
}

void check_watch(const BattleContext& ctx) {
    const auto& move = pet(ctx, kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK((move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && move.must_hit &&
           move.priority == 0 && move.maxPP == 10 && move.carryEffects.empty() && hit.size() == 2 &&
           hit[0].effect.id == kEffect && hit[0].effect.args.owned_int_args == std::vector{kOwner,kFoe,2,2} &&
           hit[1].effect.id == 47 && hit[1].effect.args.owned_int_args == std::vector{kOwner,kFoe,3}),
          "real full 23998 carries original watch and stat-drop immunity with original finite PP");
    for (State timing : {kFirst, kSecond}) {
        const auto* n = record(ctx, timing);
        CHECK(n && n->owner() == kFoe && n->getRegisteredRound() <= ctx.roundCount && n->getDurationRounds() == 2 &&
                  n->scope_ == EffectScope::ON_STAGE && n->valid_id_ == ctx.round_effect_valid_id[kFoe] && !n->once_ &&
                  n->getTriggerState() == timing && !n->isExpired(ctx.roundCount),
              "both actual AFTER_ACTION records belong to the watched side with the original live window");
        const auto& e = *n->getEffect();
        CHECK((e.id == kEffect && e.logic == hit[0].effect.logic && EffectFactory::is_clone_audited(e) &&
               e.args.owned_int_args == std::vector{kOwner,2} && e.args.owned_vec_offsets == std::vector{0} &&
               e.args.owned_vec_sizes == std::vector{2}), "the original two-int tick is tagged and audited, not repurposed");
    }
    CHECK(std::ranges::any_of(ctx.rule_center_.entries(), [&](const auto& t) {
        return t.source_effect_id == 47 && t.target == kOwner && t.subtype == int(ImmunityType::STAT_DROP) &&
               !ctx.rule_center_.is_expired(t, ctx.roundCount);
    }), "the second genuine coeffect also created its ordinary stat-drop immunity");
}

void prepare(Source& game) {
    const auto& ctx = game.context();
    CHECK(!record(ctx, kFirst) && !record(ctx, kSecond) && !ticket(ctx) && ctx.plugin_storage.empty(), "no synthetic input state");
    const auto& move = pet(ctx, kOwner).skills[0];
    const int pp = move.pp;
    turn(game, Action::SelectSkill, 0, Action::Skip);
    check_watch(ctx);
    CHECK(move.pp == pp - 1 && !ticket(ctx) && !battle_int_slot(ctx, kKey), "no actual watched attribute action yet, original PP spent");
}

void check_ticket(const BattleContext& ctx, int count) {
    const auto* t = ticket(ctx);
    CHECK(battle_int_slot(ctx, kKey) == 1, "738 watched a genuine attribute action and set the original typed marker");
    CHECK(t && t->source_owner == kFoe && t->target == kFoe && t->source_slot == -1 && t->remaining_counts == count &&
              t->remaining_rounds == 0 && t->category == RuleCategory::HIT_INVALID_ATTACK &&
              t->subtype == int(HitInvalidMode::kFullNull) && t->scope == EffectScope::ON_STAGE && !t->condition,
          "the original 738 full-null ticket is counted, unconditional, and keyed by the watched defender");
}

void attribute(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kFoe).skills[0];
    check_native(move, 4, {5,100,1});
    const int pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    turn(game, Action::Skip, 0, Action::SelectSkill);
    CHECK(move.id == kAttr && move.pp == pp - 1 && ctx.ability_levels[kFoe][5] == 1 &&
              count_events(ctx, from, [](const auto& e) {
                  return e.type == EventType::EVENT_SKILL_USED && e.actor == kFoe && e.skill_id == kAttr;
              }) == 1, "the watched move is a real used Attribute and it sets actual Accuracy");
    check_ticket(ctx, 2);
}

int attack(auto& game, bool null, bool fight_back = false) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx, kOwner).skills[1];
    const auto& foe = pet(ctx, kFoe).skills[1];
    CHECK(own.id == kBasic && foe.id == kBasic && own.must_hit && foe.must_hit, "genuine normal attack probes are unchanged");
    const int hp = pet(ctx, kFoe).hp(), own_hp = pet(ctx, kOwner).hp(), own_pp = own.pp, foe_pp = foe.pp;
    turn(game, Action::SelectSkill, 1, fight_back ? Action::SelectSkill : Action::Skip, 1);
    const int red = hp - pet(ctx, kFoe).hp();
    CHECK(own.pp == own_pp - 1 && foe.pp == foe_pp - int(fight_back), "authentic attempts spend original finite PP");
    CHECK((null ? red == 0 : red > 0) && ctx.ws.hit_invalid_zero_damage[kOwner] == null,
          "738 cloned defender-side ticket nulls the actual incoming hit, not the watched side's own attack");
    CHECK((pet(ctx, kOwner).hp() < own_hp) == fight_back && !ctx.ws.hit_invalid_zero_damage[kFoe],
          "the watched side's real ordinary hit is not nulled by its own original ticket");
    std::cout << "738: red=" << red << " null=" << null << " left=" << (ticket(ctx) ? ticket(ctx)->remaining_counts : -1) << std::endl;
    return red;
}

struct Exact {
    StoredCheckpoint stored;
    decltype(BattleContext::abnormal_status_end_round) timers;
    explicit Exact(const BattleContext& ctx) : stored(ctx), timers(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx, const char* label) const {
        stored.matches(ctx, label);
        CHECK(timers == ctx.abnormal_status_end_round, label << ": actual raw anomaly timers differ");
    }
};

void test() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u);
    prepare(mother);
    prepare(direct);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(), "actual watch window at independent decisions");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_watch(replay);
    parked.matches(replay, "both original nodes and immunity retained on admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling, Action::Skip, 0, Action::ChoosePet, 1);
    CHECK(other.on_stage[kFoe] == 1 && other.round_effect_valid_id[kFoe] != root.round_effect_valid_id[kFoe],
          "the genuine watched side can switch to a different roster target and epoch");
    turn(*sibling, Action::Skip, 0, Action::SelectSkill);
    CHECK(!ticket(other) && !battle_int_slot(other, kKey) && other.ability_levels[kFoe][5] == 1,
          "an actual watched-side switch leaves the original ON_STAGE listener unable to react to its reserve");
    attack(*sibling, false);
    const Exact switched(other);
    parked.matches(root, "alternate action does not advance the source");
    parked.matches(replay, "alternate action leaves the copied watch untouched");
    attribute(direct);
    parked.matches(replay, "independent genuine attribute leaves the replay watch parked");
    const Exact direct_armed(direct.context());
    attribute(*fork);
    direct_armed.matches(direct.context(), "the replay's actual attribute does not advance independent play");
    const Exact armed(replay);
    armed.matches(direct.context(), "the same real attribute creates the same exact original rule ticket");
    std::string error;
    auto nested = fork->clone(error);
    CHECK(nested && error.empty(), "the genuinely armed ticket decision admits a nested clone: " << error);
    const auto& continued = nested->context();
    check_ticket(continued, 2);
    armed.matches(continued, "the live counted ticket is present before actual hits");
    for (int remaining : {1,0,-1}) {
        const bool null = remaining >= 0;
        const bool fight_back = remaining == 1;
        const Exact before(direct.context());
        const int red = attack(*nested, null, fight_back);
        before.matches(direct.context(), "continuation does not advance the parked independent game");
        const int straight = attack(direct, null, fight_back);
        CHECK_EQ(straight, red, "exact paired actual hit outcome");
        if (remaining > 0) check_ticket(continued, remaining);
        else CHECK(!ticket(continued) || ticket(continued)->remaining_counts == 0, "both actual charges were consumed; a third ordinary hit lands");
        Exact(direct.context()).matches(continued, "exact paired HP, PP, levels, raw timers, buckets, typed flag, RNG and tape");
        parked.matches(root, "nested continuation does not change the original watch decision");
        armed.matches(replay, "nested continuation does not consume its parent's ticket");
        switched.matches(other, "nested continuation does not change the actual alternate target");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
