// 1886: real 28439 [1886:5,2,50] watches a real break of full 25587.
// The break arrives from real 19242, and the next two attacks are mitigated.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1886;
constexpr int kMove = 28439, kWindow = 25587, kBreak = 19242, kBasic = 10037;
constexpr int kCount = 991886000, kPct = 991886100;
constexpr State kTiming = State::BATTLE_ROUND_START;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "watched owner", {kMove, kWindow, kBasic, kBasic, kBasic}, 200, 120, 6000);
    const auto reserve = scenario::make_pet(2, "owner reserve", {kMove, kWindow, kBasic, kBasic, kBasic}, 200, 120, 6000);
    const auto foe = scenario::make_pet(3, "opposing breaker", {kBreak, kBasic, kBasic, kBasic, kBasic}, 100, 210, 7000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner, reserve, empty, empty, empty, empty}),
            SeerRobot({foe, empty, empty, empty, empty, empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void turn(auto& game, Action own, int own_slot, Action foe, int foe_slot = 0) {
    const auto& ctx = game.context();
    const int now = ctx.roundCount;
    submit(game, kOwner, own, own_slot);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, now + 1, "the real input pair completes one round");
}

bool original_window(const BattleContext& ctx) {
    const auto& bucket = ctx.skills_effects.at(State::BATTLE_ROUND_END, kOwner);
    return std::ranges::any_of(bucket, [&](const auto& p) {
        const auto& n = p.second;
        return n.source_id_ == 922 && n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.isExpired(ctx.roundCount);
    });
}

const ContinuousEffect* reduction(const BattleContext& ctx) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key, node] : ctx.skills_effects.at(kTiming, kOwner)) {
        if (node.source_id_ != kEffect) continue;
        CHECK(!found, "one original reduction node occupies the real round-start bucket");
        found = &node;
    }
    return found;
}

int watcher(const BattleContext& ctx) {
    const auto& watchers = ctx.event_center_.watchers();
    CHECK(watchers.size() == 1, "the cast installs exactly one genuine break watcher");
    const auto& [handle, w] = *watchers.begin();
    CHECK(w.type == EventType::EVENT_BREAK && w.owner == kOwner && w.register_round == 0 && w.duration_rounds == 5 &&
              !w.once && w.scope_ == WatcherScope::TEAM && w.valid_id_ == 0 && w.source_effect_id == 0 && w.clone_copyable,
          "genuine watcher retains original TEAM scope, lifetime, epoch and source metadata");
    return handle;
}

void check_tick(const BattleContext& ctx, int start) {
    const auto* n = reduction(ctx);
    CHECK(n, "1886 clone retains the actual two-round reduction node");
    const auto& e = *n->getEffect();
    const auto& cast = pet(ctx, kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect;
    CHECK((n->getTriggerState() == kTiming && n->owner() == kOwner && n->source_id_ == kEffect &&
           n->getRegisteredRound() == start && n->getDurationRounds() == 2 && n->scope_ == EffectScope::ON_STAGE &&
           n->valid_id_ == ctx.round_effect_valid_id[kOwner] && !n->once_ && n->isRoundEffect() &&
           e.id == kEffect && e.left_round == 2 && e.owner == kOwner && e.priority == 0 &&
           e.args.owned_int_args == std::vector{kOwner,50} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{2} && e.logic == cast.logic && EffectFactory::is_clone_audited(e)),
          "original next-round node preserves exact payload and epoch under its audited function identity");
}

int prepare(Source& game, bool window) {
    const auto& ctx = game.context();
    const auto& cast = pet(ctx, kOwner).skills[0];
    check_native(cast, kEffect, {5,2,50});
    CHECK(cast.id == kMove && cast.type == SkillType::Attribute && cast.priority == 0 && cast.accuracy == 95 &&
              cast.must_hit && cast.maxPP == 10 && cast.carryEffects.empty(), "original real watch skill and PP/must-hit are unchanged");
    CHECK(ctx.event_center_.watchers().empty() && ctx.plugin_storage.empty(), "no synthetic watcher, counter or round node");
    const auto draws = ctx.rng().draw_count();
    turn(game, Action::SelectSkill, 0, Action::Skip);
    CHECK(cast.pp == cast.maxPP - 1 && ctx.rng().draw_count() == draws && battle_int_slot(ctx, kCount) == 0 &&
              battle_int_slot(ctx, kPct) == 50 && !reduction(ctx),
          "real 1886 initially creates only its watch window and its two typed values");
    const auto& learn = pet(ctx, kOwner).skills[1];
    CHECK(learn.id == kWindow && learn.effectBranches().at(SkillExecResult::HIT).size() == 3 && learn.must_hit,
          "full real 25587 keeps all three originally assembled effects");
    const int pp = learn.pp, handle = watcher(ctx);
    turn(game, window ? Action::SelectSkill : Action::Skip, 1, Action::Skip);
    CHECK(learn.pp == pp - int(window) && original_window(ctx) == window && ctx.rng().draw_count() == draws &&
              watcher(ctx) == handle && battle_int_slot(ctx, kCount) == 0,
          "only actual 25587 creates a removable round effect without changing the natural damage cursor");
    return handle;
}

void break_turn(auto& game, bool has_window) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kFoe).skills[0];
    check_native(move, 879, {});
    CHECK(move.id == kBreak && original_window(ctx) == has_window, "real 19242 targets the intended original active window or its absence");
    const int pp = move.pp, hp = pet(ctx, kOwner).hp(), round = ctx.roundCount, epoch = ctx.round_effect_valid_id[kOwner];
    const auto from = ctx.tape_.samples().size();
    turn(game, Action::Skip, 0, Action::SelectSkill);
    CHECK(move.pp == pp - 1 && pet(ctx, kOwner).hp() < hp && ctx.ws.damage_reduce_add[kOwner][0] == 0,
          "the actual break attack itself still wounds without the future reduction");
    CHECK_EQ(count_events(ctx, from, [](const BattleEvent& e) {
        return e.type == EventType::EVENT_BREAK && e.actor == kFoe && e.target == kOwner;
    }), int(has_window), "only true removal produces the genuine 1886 input event");
    CHECK(!original_window(ctx) && ctx.round_effect_valid_id[kOwner] == epoch + int(has_window),
          "actual removal invalidates the original owner window only on success");
    CHECK(battle_int_slot(ctx, kCount) == int(has_window) && battle_int_slot(ctx, kPct) == 50,
          "1886 watcher updates its actual typed break count only for the genuine delivered break");
    if (has_window) check_tick(ctx, round + 1);
    else CHECK(!reduction(ctx), "no modeled reduction when the true break does nothing");
}

int red(auto& game, int pct) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx, kFoe).skills[1];
    const int hp = pet(ctx, kOwner).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    CHECK(move.id == kBasic && move.must_hit && move.effectBranches().empty(), "actual ordinary probe has no co-amplifier");
    turn(game, Action::Skip, 0, Action::SelectSkill, 1);
    const int dmg = hp - pet(ctx, kOwner).hp(), raw = ctx.ws.guard_detect_damage[kOwner];
    CHECK_EQ(ctx.ws.damage_reduce_add[kOwner][0], pct, "1886 round-start node supplies the actual incoming damage reduction");
    CHECK(move.pp == pp - 1 && ctx.rng().draw_count() == draws + 1 && dmg > 0 && raw > 0 &&
              dmg == raw * (100 - pct) / 100,
          "actual HP, variance and finite PP reconcile with exact rounded red reduction");
    CHECK_EQ(count_events(ctx, from, [&](const BattleEvent& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == dmg;
    }), 1, "ordinary real red event agrees with the actual HP change");
    std::cout << "1886: round=" << ctx.roundCount - 1 << " pct=" << pct << " raw=" << raw << " red=" << dmg << std::endl;
    return dmg;
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    explicit Exact(const BattleContext& ctx) : base(ctx), timers(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx, const char* desc) const {
        base.matches(ctx, desc);
        CHECK(timers == ctx.abnormal_status_end_round, desc << ": raw anomaly timers differ");
    }
};

void test() {
    Source mother(fixture(), kSeed), direct(fixture(), kSeed), control(fixture(), kSeed);
    const int handle = prepare(mother, true);
    CHECK(prepare(direct, true) == handle && prepare(control, false) == handle, "all learned real watchers use the same handle");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(), "independent play reached the decision with a real watcher and removable round window");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(watcher(replay), handle, "the original watch handle exists in the admitted fork");
    parked.matches(replay, "actual watcher and unbroken round state were copied");
    auto alternate = mother.clone();
    const auto& other = alternate->context();
    red(*alternate, 0);
    CHECK(watcher(other) == handle && battle_int_slot(other, kCount) == 0 && !reduction(other),
          "an actual different enemy action wounds but does not trigger the break listener");
    const Exact alternate_parked(other);
    parked.matches(root, "alternate attack cannot advance the source");
    parked.matches(replay, "alternate attack cannot change the awaiting break fork");
    break_turn(*fork, true);
    parked.matches(direct.context(), "actual cloned break cannot advance independent play");
    break_turn(direct, true);
    break_turn(control, false);
    CHECK(watcher(replay) == handle && replay.rng().state() == control.context().rng().state() &&
              replay.rng().draw_count() == control.context().rng().draw_count(),
          "original TEAM watcher survives the break, and true break and control used identical natural rolls");
    const Exact triggered(replay);
    triggered.matches(direct.context(), "real break reached matching stored trigger count one and a live reduction node");
    std::string error;
    auto nested = fork->clone(error);
    CHECK(nested && error.empty(), "live reduction decision admits a nested clone: " << error);
    const auto& continued = nested->context();
    check_tick(continued, replay.roundCount);
    triggered.matches(continued, "next real legal decision can also clone the newly armed reduction node");
    for (const int pct : {50,50,0}) {
        const Exact before(direct.context());
        const int muted = red(*nested, pct);
        before.matches(direct.context(), "nested replay cannot advance direct play");
        CHECK_EQ(red(direct, pct), muted, "nested and independent actual incoming damage agree");
        Exact(direct.context()).matches(continued, "exact independent continuation and original window expiry");
        const int plain = red(control, 0);
        CHECK(muted == plain * (100 - pct) / 100 && continued.rng().state() == control.context().rng().state(),
              "same natural damage draw only reduces red during the authentic two-round window");
        parked.matches(root, "continuation leaves the pre-break source untouched");
        triggered.matches(replay, "nested continuation leaves the post-break parent untouched");
        alternate_parked.matches(other, "continuation does not alter the different enemy input branch");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
