// DB 36168: native HIT [1297:20,3; 1084:250]. On this engine/DB, raw 20 is
// Blind (not the legacy Fear comment, or Crippled, which is raw 19).
// The target's breakable window and BREAK immunity come from actual DB moves.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kFull = 36168, kBreak = 1297, kFixed = 1084;
constexpr int kBasic = 10037, kFast = 16319, kWindow = 20147, kWound = 28849, kWard = 36474;
constexpr int kBlind = int(AbnormalStatusId::Blind), kFear = int(AbnormalStatusId::Fear);
constexpr int kCrippled = int(AbnormalStatusId::Crippled);
constexpr int kOwnerMax = 24000, kFoeMax = 12002, kReserveMax = 9002;
constexpr unsigned kHitSeed = 1234, kMissSeed = 4;
static_assert(kBlind == 20 && kCrippled == 19 && kFear == 6);

std::array<SeerRobot, 2> fixture(bool with_ward = false) {
    const auto owner = scenario::make_pet(4427, "native 36168 learner", {kFull,kBasic,kFast,kBasic,kBasic}, 240,220,kOwnerMax);
    const auto foe = scenario::make_pet(2, "native timed recovery and initial wound", {kWound,kWindow,kBasic,with_ward ? kWard : kBasic,kBasic}, 140,180,kFoeMax);
    const auto reserve = scenario::make_pet(3, "clean replacement with an independent max HP", {kBasic,kBasic,kBasic,kBasic,kBasic}, 140,180,kReserveMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const Effect& assembly(const BattleContext& ctx) {
    const auto& m = pet(ctx,kOwner).skills[0];
    CHECK(m.id == kFull && m.type == SkillType::Physical && m.power == 85 && m.accuracy == 96 &&
          !m.must_hit && m.priority == 3 && m.maxPP == 20 && m.critical_strike_rate == 0 &&
          m.carryEffects.empty() && m.arg_overrides_.empty() && m.disabled_.empty(),
          "36168 retains its unchanged ordinary accuracy, +3, finite PP, damage and no overrides");
    const auto& branches = m.effectBranches();
    const auto& hit = branches.at(SkillExecResult::HIT);
    CHECK(branches.size() == 1 && hit.size() == 2 && hit[0].effect.id == kBreak && hit[1].effect.id == kFixed &&
          hit[0].effect.logic && !Skills::is_parsed_unit_effect(hit[0].effect) && !hit[0].effect.args.extra &&
          EffectFactory::is_clone_audited(hit[1].effect) && !hit[1].effect.args.extra &&
          hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,20,3}) &&
          hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,250}),
          "complete native HIT order and both original payloads, not isolated/sliced clauses");
    return hit[0].effect;
}

int window_nodes(const BattleContext& ctx) {
    int count = 0;
    for (const auto state : {State::BATTLE_FIRST_AFTER_ACTION,State::BATTLE_SECOND_AFTER_ACTION}) {
        for (const auto& [key,node] : ctx.skills_effects.at(state,kFoe)) {
            if (node.getEffectId() == 57 && node.isRoundEffect() && !node.isExpired(ctx.roundCount) &&
                node.valid_id_ == ctx.round_effect_valid_id[kFoe]) ++count;
        }
    }
    return count;
}

bool ward_live(const BattleContext& ctx) {
    return ctx.is_immune(kFoe,ImmunityType::BREAK,State::BATTLE_FIRST_SKILL_EFFECT);
}

void wound(Source& game) {
    const auto& ctx = game.context();
    const auto& wound = pet(ctx,kFoe).skills[0];
    const auto& basic = pet(ctx,kOwner).skills[1];
    check_native(wound,28,{2});
    CHECK(wound.id == kWound && wound.must_hit && wound.priority == 1 && wound.maxPP == 2 &&
          basic.id == kBasic && basic.must_hit && basic.effectBranches().empty(),"unaltered DB opener: HP cut and ordinary red counterattack");
    SbsRng expected(ctx.rng());
    expected.next();  // only the ordinary must-hit attack's damage variation
    submit(game,kOwner,Action::SelectSkill,1);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(wound.pp == 1 && basic.pp == basic.maxPP-1 && pet(ctx,kOwner).hp() == kOwnerMax/2 &&
          red > 0 && pet(ctx,kFoe).hp() == kFoeMax-red && cursor(ctx) == std::pair(expected.state(),expected.draw_count()),
          "actual previous wounds give real room for recovery and keep foe HP distinct from maximum");
}

void arm(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[1];
    check_native(move,57,{5,6});
    CHECK(move.id == kWindow && move.must_hit && move.maxPP == 15,"the complete actual 20147 arms its native 57 window");
    const auto before = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,1);
    fresh_decision(ctx);
    CHECK(window_nodes(ctx) == 2 && ctx.has_round_effects(kFoe) && move.pp == 14 && cursor(ctx) == before &&
          !ctx.has_any_active_abnormal_status(kFoe) && !ward_live(ctx),"genuine live breakable recovery, no prior anomaly or immunity");
}

struct Round {
    int ticket, red, heal;
    std::vector<int> fixed;
    bool operator==(const Round&) const = default;
};

enum class Path { Break, Empty, Immune, Miss };

Round cast(auto& game, Path path, bool inherited_status = false, bool swap = false) {
    const auto& ctx = game.context();
    fresh_decision(ctx);
    assembly(ctx);
    const auto& owner = pet(ctx,kOwner);
    const auto& old = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old;
    const auto& move = owner.skills[0];
    const int old_hp = old.hp(), target_hp = target.hp(), owner_hp = owner.hp();
    const int round = ctx.roundCount, pp = move.pp, epoch = ctx.round_effect_valid_id[kFoe];
    const int owner_epoch = ctx.round_effect_valid_id[kOwner], prior_window = window_nodes(ctx);
    CHECK(!swap || (ctx.on_stage[kFoe] == 0 && prior_window == 2),"clean switch really leaves a currently armed active target");
    CHECK(!swap ? ctx.has_active_abnormal_status(kFoe,kBlind) == inherited_status : !inherited_status,
          "expected live raw-status lane at skill selection");
    if (path == Path::Break || path == Path::Immune || path == Path::Miss) {
        CHECK(!swap && prior_window == 2 && ward_live(ctx) == (path == Path::Immune),"distinct native breakable/immune/miss preconditions");
    } else CHECK(swap || (!ctx.has_round_effects(kFoe) && !ward_live(ctx)),"no-effects must target a genuinely clean or previously broken window");

    const auto begin = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int ticket = witness.next()%100;
    const bool miss = path == Path::Miss, broken = path == Path::Break;
    CHECK((ticket >= move.accuracy) == miss,"DB 36168 takes the real 96% accuracy roll");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,swap ? Action::ChoosePet : Action::Skip,int(swap));
    fresh_decision(ctx);

    const int red = ctx.ws.raw_attack_damage[kOwner];
    std::vector<int> fixed, heals, reds, phases;
    int uses = 0;
    count_events(ctx,begin,[&](const BattleEvent& e) {
        if (e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe) phases.push_back(1);
        if (e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == kOwner && e.target == kFoe) {
            CHECK_EQ(e.amount,kBlind,"1297 applies the actual raw 20, not an alias guessed from source comments");
            phases.push_back(2);
        }
        if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe) {
            if (e.damage_kind == int(DamageKind::FIXED)) { fixed.push_back(e.amount); phases.push_back(3); }
            if (e.damage_kind == int(DamageKind::NORMAL)) reds.push_back(e.amount);
        }
        if (e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner) heals.push_back(e.amount);
        if (e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == kFull) ++uses;
        return false;
    });
    const int drain = (path == Path::Empty || path == Path::Immune) ? target.numericalBase[NumericalPropertyIndex::HP]/3 : 0;
    const int bonus = miss ? 0 : ((broken || inherited_status) ? 500 : 250);
    std::vector<int> expected_fixed;
    if (drain != 0) expected_fixed.push_back(drain);
    if (bonus != 0) expected_fixed.push_back(bonus);
    CHECK(fixed == expected_fixed,"separate actual fixed events: 1297 max-HP drain first, then independent original 1084 (250/500)");
    CHECK_EQ(owner.hp()-owner_hp,drain,"1297 non-success drain restores exactly the real fixed debit to the wounded caster");
    CHECK(heals == (drain == 0 ? std::vector<int>{} : std::vector{drain}),"separate original drain recovery event (none on success or natural miss)");
    CHECK(phases == (broken ? std::vector{1,2,3} : std::vector<int>(expected_fixed.size(),3)),
          "real break then raw anomaly then doubled 1084 on one hit; no fake break or anomaly on other paths");
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && uses == 1 && (red > 0) == !miss &&
          reds == (miss ? std::vector<int>{} : std::vector{red}) && target_hp-target.hp() == red+drain+bonus &&
          cursor(ctx) == std::pair(witness.state(),witness.draw_count()) && ctx.effect_arg_faults.empty(),
          "actual HP equals attributed red + drain + fixed, with original PP use and exact RNG draws");
    CHECK(ctx.round_effect_valid_id[kOwner] == owner_epoch && !ctx.has_active_abnormal_status(kFoe,kFear) &&
          !ctx.has_active_abnormal_status(kFoe,kCrippled),"no other owner epoch or unrelated anomaly is touched");
    if (!swap) CHECK_EQ(ctx.round_effect_valid_id[kFoe],epoch+int(broken),"only a genuine 1297 break advances the native target epoch");
    if (broken) CHECK(window_nodes(ctx) == 0 && !ctx.has_round_effects(kFoe) &&
                      ctx.get_abnormal_status_end_round(kFoe,kBlind) == round+2 && ctx.has_active_abnormal_status(kFoe,kBlind),
                      "1297 actually invalidates the live window and writes the original two-round raw 20 timer");
    else if (path == Path::Immune || miss) CHECK(window_nodes(ctx) == 2 && !ctx.has_any_active_abnormal_status(kFoe),
                                                "natural miss or native immunity leaves the live window and no anomaly");
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp && !ctx.has_any_active_abnormal_status(kFoe),
                    "replacement alone gets its own max-HP drain; parked original HP is untouched");
    std::cout << "[99331] " << (broken ? "break" : miss ? "miss" : path == Path::Immune ? "immune" : swap ? "switched" : "empty")
              << " round=" << round << " roll=" << ticket << " red=" << red << " drain/heal=" << drain
              << " 1084=" << bonus << " raw20_end=" << ctx.get_abnormal_status_end_round(kFoe,kBlind)
              << " target_epoch=" << ctx.round_effect_valid_id[kFoe] << " nodes57=" << window_nodes(ctx) << std::endl;
    return {ticket,red,drain,std::move(fixed)};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    std::array<int,2> epochs;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)),
        epochs{ctx.round_effect_valid_id[0],ctx.round_effect_valid_id[1]} {}
    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx) &&
              epochs == (std::array{ctx.round_effect_valid_id[0],ctx.round_effect_valid_id[1]}),
              label << ": raw anomaly timers, exact RNG and break epochs must also agree");
    }
};

void copied_1297_status(const BattleContext& ctx, int original_end) {
    CHECK_EQ(ctx.get_abnormal_status_end_round(kFoe,kBlind),original_end,
             "1297 clone-only result: the original successful break's raw-20 timer must survive materialization");
    CHECK(ctx.has_active_abnormal_status(kFoe,kBlind),"1297 clone-only result remains active at the next genuine decision");
}

void test_replay() {
    Source source(fixture(),kHitSeed), direct(fixture(),kHitSeed), clean(fixture(),kHitSeed);
    for (auto* b : {&source,&direct,&clean}) wound(*b);
    arm(source);
    arm(direct);
    const auto& root = source.context();
    const Exact armed(root);
    armed.matches(direct.context(),"independent same-seed FSM before original successful break");
    auto first = source.clone();
    auto sibling = source.clone();
    CHECK(EffectFactory::is_clone_audited(assembly(first->context())),"1297 passed real clone admission with its native registration");
    armed.matches(first->context(),"pre-cast clone retains genuine 57 window");
    const auto a = cast(*first,Path::Break);
    armed.matches(root,"a genuine successful break on the clone cannot change the source");
    armed.matches(sibling->context(),"a genuine successful break on the clone cannot change its sibling");
    const auto alt = cast(*sibling,Path::Empty,false,true);
    const Exact alternate(sibling->context());
    const auto no_window = cast(clean,Path::Empty);
    CHECK(a.ticket == alt.ticket && a.ticket == no_window.ticket && a.red == no_window.red &&
          a.fixed == std::vector{500} && alt.heal == kReserveMax/3 && no_window.heal == kFoeMax/3,
          "same seed and red separate real same-hit 1084 doubling from both native max-HP drains");
    CHECK(a == cast(source,Path::Break) && a == cast(direct,Path::Break),"a genuine same-seed hit reproduces the clone's exact result");
    const Exact broken(root);
    broken.matches(direct.context(),"independent hit reproduces the true source post-break decision");
    broken.matches(first->context(),"same selected moves reproduce the full tape, buckets, HP, PP, status and RNG");

    const int end = root.get_abnormal_status_end_round(kFoe,kBlind);
    auto replay = source.clone();
    auto& ctx = replay->context();
    // MUT anchor: remove only the raw 20 result from this already-admitted copy.
    copied_1297_status(ctx,end);
    broken.matches(ctx,"post-cast clone keeps the actual 1297 status and all other outcomes");
    for (bool retained : {true,false}) {
        const Exact before(direct.context());
        const auto next = cast(*replay,Path::Empty,retained);
        before.matches(direct.context(),"advancing the replay cannot advance the independent battle");
        CHECK(next == cast(direct,Path::Empty,retained),"same-seed follow-up matches the actual drain and co-carrier bonus");
        CHECK(!ctx.has_active_abnormal_status(kFoe,kBlind),"real two-round 1297 anomaly naturally expires without rewriting it");
        Exact(direct.context()).matches(ctx,"independent continuation matches through expiry and next unboosted hit");
        broken.matches(root,"continuations leave the original post-break source unchanged");
        alternate.matches(sibling->context(),"continuations leave the truly switched target branch unchanged");
    }
}

void test_miss() {
    Source source(fixture(),kMissSeed), direct(fixture(),kMissSeed);
    for (auto* b : {&source,&direct}) { wound(*b); arm(*b); }
    const Exact armed(source.context());
    auto replay = source.clone();
    const auto miss = cast(*replay,Path::Miss);
    CHECK(miss.ticket == 96 && miss == cast(direct,Path::Miss),"real boundary miss consumes PP but never runs either native HIT clause");
    Exact(direct.context()).matches(replay->context(),"same-seed real miss preserves the actual live 57 window");
    CHECK(cast(*replay,Path::Break) == cast(direct,Path::Break),"the next natural hit breaks the preserved window");
    Exact(direct.context()).matches(replay->context(),"same-seed recovery from the miss matches");
    armed.matches(source.context(),"miss and recovery in a clone do not change its source");
}

void test_native_ward() {
    // 821 itself is not clone-audited. Keep this genuine defensive carrier in a
    // separate native-FSM control, not in the clone roster and not a test-only ticket.
    Source warded(fixture(true),kHitSeed);
    wound(warded);
    arm(warded);
    const auto& ctx = warded.context();
    const auto& move = pet(ctx,kFoe).skills[3];
    const auto& branch = move.effectBranches().at(SkillExecResult::HIT);
    CHECK(move.id == kWard && move.accuracy == 95 && !move.must_hit && move.maxPP == 5 &&
          branch.size() == 1 && branch.front().effect.id == 821 &&
          branch.front().effect.args.owned_int_args == std::vector({kOwner,kFoe,1}),"full native 36474, genuine 821 without altered odds or payload");
    const auto& fast = pet(ctx,kOwner).skills[2];
    CHECK(fast.id == kFast && fast.must_hit && fast.priority == 2 && fast.effectBranches().empty(),
          "original +2 move makes the real ward skill act second without changing priority or accuracy");
    SbsRng witness(ctx.rng());
    witness.next();  // must-hit +2 damage variation, before the genuine 36474
    CHECK(witness.next()%100 < 95,"the native ward attack lands naturally as the second mover");
    witness.next();
    submit(warded,kOwner,Action::SelectSkill,2);
    submit(warded,kFoe,Action::SelectSkill,3);
    fresh_decision(ctx);
    CHECK(move.pp == 4 && ward_live(ctx) && window_nodes(ctx) == 2 &&
          ctx.preemptive_right == PreemptiveRight::SEER_ROBOT_1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "real later 36474 established a live native break ward over an existing 57 window; PP=" << move.pp
          << " ward=" << ward_live(ctx) << " window=" << window_nodes(ctx) << " rng=" << ctx.rng().draw_count()
          << '/' << witness.draw_count());
    const auto immune = cast(warded,Path::Immune);
    CHECK(immune.heal == kFoeMax/3 && !ward_live(ctx),"immunity falls through to drain; the original ward expires without forced removal");
    cast(warded,Path::Break);
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test_replay();
    test_miss();
    test_native_ward();
}
