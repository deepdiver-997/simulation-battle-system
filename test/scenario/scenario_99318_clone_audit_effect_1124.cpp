// Complete 30466 retains its ancient ward and original post-break extra red multiplier.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1124, kFull = 30466, kNaturallyMisses = 32197;
constexpr int kOriginalWindow = 20355, kBasic = 10037, kBurnMove = 30965, kBurn = int(AbnormalStatusId::Burn);
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot,2> fixture() {
    const auto bar = std::array{kFull,kNaturallyMisses,kBasic,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"actual break-and-amplify caster",bar,210,220,7000);
    const auto alt = scenario::make_pet(1,"actual alternate owner",bar,210,220,7000);
    const auto foe = scenario::make_pet(2,"true ordinary critical window and Burn source",{kOriginalWindow,kBurnMove,kBasic,kBasic,kBasic},150,180,12500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,alt,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* bridge(const BattleContext& ctx) {
    const ContinuousEffect* found = nullptr;
    for (const auto& [key,item] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (item.source_id_ != kEffect || item.isExpired(ctx.roundCount) || item.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
        const auto& e = *item.getEffect();
        const auto& branch = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT);
        CHECK(!found && item.getRegisteredRound() == 2 && item.getDurationRounds() == 2 && item.scope_ == EffectScope::ON_STAGE &&
                  item.owner() == kOwner && !item.once_ && item.getTriggerState() == kTiming &&
                  e.id == kEffect && e.logic == branch.front().effect.logic && EffectFactory::is_clone_audited(e) &&
                  e.args.owned_int_args == std::vector({kOwner,kFoe,100}) && e.args.owned_vec_offsets == std::vector({0}) &&
                  e.args.owned_vec_sizes == std::vector({3}),"original true extra red bridge retains on-stage copy semantics and exact payload");
        found = &item;
    }
    return found;
}

void prepare(Source& game,bool active) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,58,{2});
    CHECK(move.id == kOriginalWindow && move.must_hit && move.maxPP == 10,"original real opponent round window uses finite native move");
    const int pp = move.pp;
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,active ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    CHECK(pp-move.pp == int(active) && ctx.has_round_effects(kFoe) == active && cursor(ctx) == rng,
          "non-default original opponent window established from actual legal use");
}

int open(Source& game,bool target_window,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[int(miss)];
    if (miss) check_native(move,kEffect,{2,100});
    else {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(hit.size() == 2 && hit[0].effect.id == kEffect && hit[1].effect.id == 48 &&
                  hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe,2,100}) && hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,3}) &&
                  EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect),
              "entire genuine native carrier retains both effects and exact ordered argument ownership");
    }
    CHECK(move.id == (miss ? kNaturallyMisses : kFull) && move.type == SkillType::Physical && !move.must_hit && move.priority == 3 &&
              move.power == (miss ? 85 : 90) && move.accuracy == (miss ? 95 : 100) && move.maxPP == (miss ? 20 : 15),
          "whole original physical carriers retain native hit, priority and PP");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp, epoch = ctx.round_effect_valid_id[kFoe];
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    CHECK((rng.next()%100 >= move.accuracy) == miss,"original natural miss and full-hit witnesses use original dice");
    if (!miss) rng.next();
    submit(game,kOwner,Action::SelectSkill,int(miss));
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const bool broke = target_window && !miss;
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(pp-move.pp == 1 && (red > 0) == !miss && ctx.ws.raw_attack_damage[kOwner] == red &&
              ctx.has_round_effects(kFoe) == (target_window && !broke) && bool(bridge(ctx)) == broke &&
              (ctx.round_effect_valid_id[kFoe] != epoch) == broke && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "actual original hit and only successful break create the copied extra red bridge, not damage on its installation round");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_BREAK && e.actor == kOwner && e.target == kFoe;
    }),int(broke),"only original successful removal emits the real break event");
    if (!miss) CHECK(ctx.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT),"genuine independent ancient ward survives full cast even when no window can be broken");
    return red;
}

int strike(auto& game,bool incoming=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[2];
    const auto& rival = pet(ctx,kFoe).skills[1];
    CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty(),"genuine ordinary native red followup adds no effects");
    if (incoming) {
        check_native(rival,756,{100,kBurn});
        CHECK(rival.id == kBurnMove && !rival.must_hit,"genuine natural incoming modern Burn source");
    }
    const int hp = pet(ctx,kFoe).hp(), self = pet(ctx,kOwner).hp(), pp = move.pp, opp_pp = rival.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng rng(ctx.rng());
    rng.next();
    if (incoming) {
        CHECK(rng.next()%100 < rival.accuracy,"genuine Burn attack hits on its own original ticket");
        rng.next();
    }
    submit(game,kOwner,Action::SelectSkill,2);
    submit(game,kFoe,incoming ? Action::SelectSkill : Action::Skip,int(incoming));
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kFoe).hp(), taken = self-pet(ctx,kOwner).hp();
    CHECK(red > 0 && (taken > 0) == incoming && pp-move.pp == 1 && opp_pp-rival.pp == int(incoming) &&
              cursor(ctx) == std::pair(rng.state(),rng.draw_count()),"actual original red, finite PP and exact real variance draws match");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),1,"true final HP debit has a matching native red event after multiplier");
    if (incoming) CHECK(!ctx.has_active_abnormal_status(kOwner,kBurn) && taken == ctx.ws.raw_attack_damage[kFoe],"preserved actual ancient ward prevents true incoming Burn but not the ordinary real red hit");
    return red;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": same raw timers and exact RNG");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), no_window(fixture(),1234u), missed(fixture(),14u), ward(fixture(),1234u);
    for (auto* g : {&mother,&direct,&missed,&ward}) prepare(*g,true);
    prepare(no_window,false);
    const int original = open(mother,true), reference = open(direct,true), base = open(no_window,false);
    CHECK(original == reference && original == base,"authentic break carrier leaves its opening damage unamplified compared to empty native control");
    open(missed,true,true);
    open(ward,true);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"live independent successful original break and copied ward match decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK(bridge(replay) && replay.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT),"real cloned extra-red bridge and independent ancient ward both remain");
    parked.matches(replay,"exact admitted genuine branch retains the original break and ward history");
    auto guarded = ward.clone();
    strike(*guarded,true);
    auto sibling = mother.clone();
    const auto& alternative = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(alternative);
    CHECK(alternative.on_stage[kOwner] == 1 && !bridge(alternative) && cursor(alternative) == cursor(root),
          "actual caster switch revokes original on-stage window without altering the native dice");
    const int replaced = strike(*sibling);
    const Exact different(alternative);
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const int actual = strike(*fork), ordinary = strike(no_window);
        CHECK_EQ(actual,i<2 ? 2*ordinary : ordinary,"1124 copied genuine post-break bridge doubles the actual final red before expiry");
        if (i == 0) CHECK_EQ(replaced,ordinary,"genuine fresh replacement deals ordinary red on the same variance");
        before.matches(direct.context(),"advancing cloned original caster cannot change independent replay");
        const int expected = strike(direct);
        CHECK_EQ(actual,expected,"same real hit output from cloned and independent battles");
        Exact(direct.context()).matches(replay,"same genuine HP, stages, PP, timer buckets, RNG and full event tape");
        parked.matches(root,"real copied bridge cannot change originating decision");
        different.matches(alternative,"true different caster remains independent after ordinary hit");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
