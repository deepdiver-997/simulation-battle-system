// Effect 1959: full DB 36781 [494,1959]/[100,30]. An actual 1056 round
// seal is broken before applying Modern Silence; a surviving count ward can
// block the application and trigger the original red-damage increase.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1;
constexpr int kMove = 36781, kRound = 31034, kCount = 28169, kAttack = 10037, kGrowl = 20002;
constexpr int kSilence = static_cast<int>(AbnormalStatusId::Silence);
constexpr int kPhysicalAttack = static_cast<int>(NumericalPropertyIndex::PHYSICAL_ATTACK);
constexpr int kMaxHp = 4000, kSilenceTick = kMaxHp / 8;

enum class Setup { NoRound, Round, Ward };

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit fixture", {kMove, kGrowl, kAttack, kAttack, kAttack}, 200, 100, kMaxHp);
    const auto foe = scenario::make_pet(2, "audit fixture", {kRound, kCount, kAttack, kAttack, kAttack}, 100, 100, kMaxHp);
    const auto reserve = scenario::make_pet(3, "audit fixture", {kAttack, kAttack, kAttack, kAttack, kAttack}, 90, 100, kMaxHp);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, empty, empty, empty, empty, empty}),
            SeerRobot({foe, reserve, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

bool has_ticket(const BattleContext& ctx, int effect) {
    // The probed SEAL uses decrementing remaining_rounds, not an absolute window.
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id == effect && (t.remaining_rounds > 0 || t.remaining_counts > 0)) return true;
    }
    return false;
}

int red(const BattleContext& ctx, std::size_t from, int actor) {
    int damage = 0;
    const auto& tape = ctx.tape_.samples();
    for (std::size_t i = from; i < tape.size(); ++i) {
        for (const auto& e : tape[i].events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == actor && e.target == 1 - actor &&
                e.damage_kind == static_cast<int>(DamageKind::NORMAL)) damage += e.amount;
        }
    }
    return damage;
}

template <typename Game>
void foe_move(Game& game, int slot) {
    submit(game, kOwner, Action::Skip);
    submit(game, kFoe, Action::SelectSkill, slot);
    fresh_decision(game.context());
}

int prepare(Source& source, Setup setup) {
    const auto& ctx = source.context();
    const auto& move = pet(ctx, kOwner).skills[0];
    CHECK(move.id == kMove && move.type == SkillType::Physical && move.power == 110 && move.accuracy == 95 &&
              move.priority == 2 && move.must_hit && move.maxPP == 10 && move.carryEffects.empty(),
          "36781 keeps the complete DB attack and its original hit rules");
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.effectBranches().size() == 1 && hit.size() == 2, "both original native HIT clauses are assembled");
    CHECK(hit[0].effect.id == 494 && EffectFactory::is_clone_audited(hit[0].effect) &&
              hit[0].effect.args.owned_int_args == std::vector({kOwner, kFoe}), "494 remains intact without adding artificial stages");
    CHECK(hit[1].effect.id == 1959 && EffectFactory::is_clone_audited(hit[1].effect) &&
              hit[1].effect.args.owned_int_args == std::vector({kOwner, kFoe, 100, kSilence}),
          "native cast keeps its guaranteed application and DB status 30 rather than Burn");
    check_native(pet(ctx, kOwner).skills[1], 5, {kPhysicalAttack, 100, -1});
    submit(source, kOwner, setup == Setup::NoRound ? Action::Skip : Action::SelectSkill, 1);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(ctx.ability_levels[kFoe][kPhysicalAttack], setup == Setup::NoRound ? 0 : -1,
             "the genuine drop gives the opposing 1056 grounds for reversal");
    if (setup == Setup::Ward) foe_move(source, 1);
    else {
        submit(source, kOwner, Action::Skip);
        submit(source, kFoe, Action::Skip);
        fresh_decision(ctx);
    }
    foe_move(source, 0);
    CHECK_EQ(has_ticket(ctx, 1056), setup != Setup::NoRound, "only a real reversal leaves a 1056 seal before 1959");
    CHECK_EQ(ctx.rule_center_.has_round_type(kFoe), setup != Setup::NoRound, "the actual 1056 seal qualifies as a breakable round type");
    CHECK_EQ(has_ticket(ctx, 1440), setup == Setup::Ward, "only the full real 28169 provides a Modern count ward");
    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx, kFoe).hp(), pp = move.pp;
    submit(source, kOwner, Action::SelectSkill, 0);
    submit(source, kFoe, Action::Skip);
    fresh_decision(ctx);
    CHECK_EQ(move.pp, pp - 1, "the complete actual attack paid PP");
    CHECK(!has_ticket(ctx, 1056), "the cast actually removed the prior round seal");
    const bool applied = setup == Setup::Round;
    const int damage = red(ctx, from, kOwner);
    CHECK(damage > 0, "the actual carrier dealt red damage in all three paths");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe && e.amount == kSilence;
    }), int(applied), "only a broken unwarded round window receives actual Modern Silence");
    CHECK_EQ(ctx.has_active_abnormal_status(kFoe, kSilence), applied, "the stored status agrees with the actual application");
    CHECK_EQ(hp - pet(ctx, kFoe).hp(), damage + (applied ? kSilenceTick : 0), "true HP includes red and the actual end-of-round Silence damage");
    CHECK_EQ(damage, ctx.ws.raw_attack_damage[kOwner] * (setup == Setup::Ward ? 2 : 1),
             "double red only after a real break whose application was prevented");
    CHECK(!has_ticket(ctx, 1440), "the authentic application consumes the Modern count ward in the failure branch");
    return ctx.get_abnormal_status_end_round(kFoe, kSilence);
}

void fifth(auto& source, bool silenced) {
    const auto& ctx = source.context();
    const auto from = ctx.tape_.samples().size();
    const int hp = pet(ctx, kOwner).hp(), foe_hp = pet(ctx, kFoe).hp();
    foe_move(source, 4);
    const int damage = red(ctx, from, kFoe);
    CHECK(silenced ? damage == 0 : damage > 0, "only live Silence blocks the real fifth-slot attack");
    CHECK_EQ(hp - pet(ctx, kOwner).hp(), damage, "the selected attack's actual red loss agrees with the tape");
    CHECK_EQ(foe_hp - pet(ctx, kFoe).hp(), silenced ? kSilenceTick : 0,
             "the target's actual end-of-round HP loss stops once Silence expires");
}

void test_clone() {
    Source mother(fixture(), 1234u), direct(fixture(), 1234u), plain(fixture(), 1234u), warded(fixture(), 1234u);
    CHECK_EQ(prepare(plain, Setup::NoRound), 0, "no round break leaves no new anomaly");
    CHECK_EQ(prepare(warded, Setup::Ward), 0, "Modern ward leaves no applied Silence");
    const int end = prepare(mother, Setup::Round), same_end = prepare(direct, Setup::Round);
    const auto& root = mother.context();
    CHECK(end == same_end && end > root.roundCount, "real Silence has a nonzero raw timer at the decision");
    const Checkpoint parked(root);
    parked.matches(direct.context(), "independent plays agree after the actual break and Silence");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.abnormal_status_end_round[kFoe][kSilence], end, "1959 clone materialized the real target Silence timer");
    parked.matches(replay, "the branch preserves the actual post-break decision");

    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int reserve_hp = other.seerRobot[kFoe].elfPets[1].hp();
    submit(*sibling, kOwner, Action::Skip);
    submit(*sibling, kFoe, Action::ChoosePet, 1);
    fresh_decision(other);
    CHECK(other.on_stage[kFoe] == 1 && pet(other, kFoe).hp() == reserve_hp &&
              other.abnormal_status_end_round[kFoe][kSilence] == 0,
          "a genuine switch clears Silence only for the sibling's active target");
    fifth(*sibling, false);
    parked.matches(root, "alternate target did not advance the parked source");
    parked.matches(replay, "alternate target did not advance the replay");
    const Checkpoint switched(other);
    for (int round = root.roundCount; round <= end; ++round) {
        const Checkpoint before(direct.context());
        fifth(*fork, round < end);
        before.matches(direct.context(), "replay does not advance independent direct play");
        parked.matches(root, "the original live timer and HP stayed parked");
        switched.matches(other, "the healthy sibling was not affected by the replay damage");
        fifth(direct, round < end);
        Checkpoint(direct.context()).matches(replay, "HP, stages, PP, RNG, buckets and tape agree after a real fifth-slot action");
        CHECK(replay.abnormal_status_end_round == direct.context().abnormal_status_end_round, "raw timers agree");
    }
    CHECK_EQ(replay.abnormal_status_end_round[kFoe][kSilence], 0, "the actual raw timer clears on natural expiry");
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_clone();
}
