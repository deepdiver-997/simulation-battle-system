// Real 31565 [985,843] transfers an actual Accuracy boost to arm the
// original next-round seal. The complete second priority clause stays live.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 31565, kBuff = 20065, kBasic = 10037;
constexpr int kEffect = 985;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot, 2> fixture() {
    const auto owner = scenario::make_pet(1, "audit owner", {kMove,kBasic,kBasic,kBasic,kBasic}, 180, 150, 5500);
    const auto foe = scenario::make_pet(2, "audit target", {kBuff,kBasic,kBasic,kBasic,kBasic}, 190, 150, 6500);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}), SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }

void turn(auto& game, Action own, int own_slot, Action foe, int foe_slot = 0) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game, kOwner, own, own_slot);
    submit(game, kFoe, foe, foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount, round + 1, "real choices reach the next untouched decision");
}

const ContinuousEffect* node(const BattleContext& ctx, State timing, int source) {
    const auto& entries = ctx.skills_effects.at(timing,kOwner);
    const auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& p) { return p.second.source_id_ == source; });
    return it == entries.end() ? nullptr : &it->second;
}

bool has_seal(const BattleContext& ctx) {
    return std::ranges::any_of(ctx.rule_center_.entries(), [](const auto& t) {
        return t.category == RuleCategory::SEAL && t.source_effect_id == kEffect;
    });
}

void check_open(const BattleContext& ctx, bool transfer) {
    const auto& cast = pet(ctx,kOwner).skills[0];
    const auto& hit = cast.effectBranches().at(SkillExecResult::HIT);
    CHECK((cast.id == kMove && cast.type == SkillType::Physical && cast.power == 85 && cast.accuracy == 100 &&
           !cast.must_hit && cast.priority == 3 && cast.maxPP == 20 && cast.critical_strike_rate == 0.0f &&
           cast.carryEffects.empty() && hit.size() == 2 && hit[0].effect.id == kEffect && hit[1].effect.id == 843 &&
           hit[0].effect.args.owned_int_args == std::vector{kOwner,kFoe,1} &&
           hit[1].effect.args.owned_int_args == std::vector{kOwner,kFoe,2,2}), "real complete 31565 uses both original clauses and unmodified hit and PP");
    const auto* extra = node(ctx,State::BATTLE_FIRST_MOVE_RIGHT,843);
    CHECK(extra && extra->owner() == kOwner && extra->getRegisteredRound() == ctx.roundCount && extra->getDurationRounds() == 2 &&
              !extra->isExpired(ctx.roundCount), "genuine 843 coeffect remains an independent live runtime node");
    CHECK(ctx.ability_levels[kOwner][5] == int(transfer) && ctx.ability_levels[kFoe][5] == 0 && !has_seal(ctx),
          "real transfer has happened, but the seal itself has not yet been issued");
    const auto* bridge = node(ctx,kTiming,kEffect);
    if (!transfer) {
        CHECK(!bridge, "no actual stat transfer means no 985 bridge");
        return;
    }
    CHECK(bridge && bridge->getRegisteredRound() == ctx.roundCount && bridge->getDurationRounds() == 1 &&
              bridge->getTriggerState() == kTiming && bridge->owner() == kOwner && bridge->scope_ == EffectScope::ON_STAGE &&
              bridge->valid_id_ == ctx.round_effect_valid_id[kOwner] && !bridge->once_ && !bridge->isExpired(ctx.roundCount),
          "original 985 NextRounds bridge remains in the true owner bucket with its original epoch");
    const auto& e = *bridge->getEffect();
    CHECK((e.logic == hit[0].effect.logic && EffectFactory::is_clone_audited(e) && e.args.owned_int_args == std::vector{kOwner,kFoe,1} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3}),
          "the real owned three-int runtime clause preserves payload and audited identity");
}

void prepare(Source& game, bool transfer) {
    const auto& ctx = game.context();
    const auto& buff = pet(ctx,kFoe).skills[0];
    check_native(buff,4,{5,100,1});
    const int boost_pp = buff.pp;
    const auto rng = ctx.rng().state();
    turn(game,Action::Skip,0,transfer ? Action::SelectSkill : Action::Skip);
    CHECK(buff.id == kBuff && buff.must_hit && buff.pp == boost_pp - int(transfer) && ctx.rng().state() == rng &&
              ctx.ability_levels[kFoe][5] == int(transfer), "the real original Attribute makes only the actual enabling Accuracy boost");
    const auto from = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    const auto& cast = pet(ctx,kOwner).skills[0];
    const int hp = pet(ctx,kFoe).hp(), pp = cast.pp;
    turn(game,Action::SelectSkill,0,Action::Skip);
    CHECK(cast.pp == pp - 1 && pet(ctx,kFoe).hp() < hp && ctx.rng().draw_count() == draws + 2 && !ctx.is_second_mover(kOwner),
          "unchanged +3 31565 naturally lands and spends finite PP and the original hit/variance draws");
    const int gain = count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner && e.stat_index == 5 && e.level_delta == 1;
    });
    CHECK_EQ(gain,int(transfer),"genuine stage transfer enters the event tape only after actual prior boost");
    check_open(ctx,transfer);
}

void attribute(auto& game, bool blocked) {
    const auto& ctx = game.context();
    const int speed = ctx.ability_levels[kFoe][5], pp = pet(ctx,kFoe).skills[0].pp;
    const auto from = ctx.tape_.samples().size();
    turn(game,Action::Skip,0,Action::SelectSkill);
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.actor == kOwner && e.target == kFoe &&
               e.amount == kEffect && e.blocked && e.grant_id > 0;
    }),int(blocked),"985 cloned next-round bridge emits actual attribute-block resolution");
    CHECK(ctx.ability_levels[kFoe][5] == speed + int(!blocked) && pet(ctx,kFoe).skills[0].pp == pp - 1 && !has_seal(ctx),
          "actual attempted attribute spends PP; only unsealed rounds gain Accuracy; original one-round seal expires naturally");
    std::cout << "985: round=" << ctx.roundCount - 1 << " blocked=" << blocked << " final_accuracy=" << ctx.ability_levels[kFoe][5] << std::endl;
}

struct Exact {
    Checkpoint full;
    decltype(BattleContext::abnormal_status_end_round) timers;
    std::uint64_t draws;
    explicit Exact(const BattleContext& ctx) : full(ctx), timers(ctx.abnormal_status_end_round), draws(ctx.rng().draw_count()) {}
    void matches(const BattleContext& ctx, const char* label) const {
        full.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && draws == ctx.rng().draw_count(),label << ": exact raw timers and RNG draw count");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), control(fixture(),1234u);
    prepare(mother,true);
    prepare(direct,true);
    prepare(control,false);
    attribute(control,false);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual stat transfer and original round window produce the same decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    check_open(replay,true);
    parked.matches(replay,"both actual coeffects and their runtime states are copied");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int hp = pet(other,kOwner).hp(), pp = pet(other,kFoe).skills[1].pp;
    const auto from = other.tape_.samples().size();
    turn(*sibling,Action::Skip,0,Action::SelectSkill,1);
    CHECK(pet(other,kOwner).hp() < hp && pet(other,kFoe).skills[1].pp == pp - 1 && !has_seal(other) &&
              count_events(other,from,[](const auto& e) { return e.type == EventType::EVENT_SKILL_ARMOR_RESOLVED && e.amount == kEffect; }) == 0,
          "a different real attack lands despite the attribute-only seal");
    attribute(*sibling,false);
    const Exact alternate(other);
    parked.matches(root,"alternate attack and later casting cannot advance the original");
    parked.matches(replay,"alternate attack does not consume time in the replay window");
    for (bool blocked : {true,false,false}) {
        const Exact before(direct.context());
        attribute(*fork,blocked);
        before.matches(direct.context(),"replay's own actions cannot advance independent play");
        attribute(direct,blocked);
        Exact(direct.context()).matches(replay,"matched real seal, coeffect, HP, PP, raw timers, buckets, RNG and tape through natural expiry");
        parked.matches(root,"paired replay does not advance the root");
        alternate.matches(other,"paired replay does not advance the genuine alternate action branch");
    }
}
}  // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
