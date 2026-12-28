// Authentic 19718 and 15517 use reciprocal 25% and 12.5% critical windows.
// Observe the untouched engine chance site rather than forcing any pick.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kQuarter = 19718, kEighth = 15517, kBasic = 10037, kRounds = 5;
constexpr State kTiming = State::BATTLE_ROUND_START;

std::array<SeerRobot,2> fixture() {
    const auto moves = std::array{kQuarter,kEighth,kBasic,kBasic,kBasic};
    const auto caster = scenario::make_pet(1,"reciprocal crit caster",moves,200,220,6700);
    const auto reserve = scenario::make_pet(2,"reciprocal crit reserve",moves,190,220,6700);
    const auto foe = scenario::make_pet(3,"reciprocal crit target",{kBasic,kBasic,kBasic,kBasic,kBasic},140,180,8100);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* live(const BattleContext& ctx) {
    for (const auto& [key,n] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (n.source_id_ == 498 && n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.isExpired(ctx.roundCount)) return &n;
    }
    return nullptr;
}

void shape(const BattleContext& ctx,int start,int slot) {
    const auto* n = live(ctx);
    CHECK(n && n->getTriggerState() == kTiming && n->getRegisteredRound() == start && n->getDurationRounds() == kRounds &&
              n->owner() == kOwner && n->scope_ == EffectScope::ON_STAGE && !n->once_,"actual round-start reciprocal window preserves original owner, epoch, lifetime and source");
    const auto& e = *n->getEffect();
    const auto& cast = pet(ctx,kOwner).skills[slot].effectBranches().at(SkillExecResult::HIT).front().effect;
    CHECK((e.id == 498 && e.logic == cast.logic && e.args.owned_int_args == std::vector{kOwner,kFoe,slot == 0 ? 4 : 8} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3} &&
           EffectFactory::is_clone_audited(e) && !e.args.extra),"the original reciprocal denominator remains owned by the native outcome tick");
}

struct Samples final : ChanceResolver {
    std::vector<ChancePick> outcomes;
    bool should_enumerate(const ChancePoint&) const override { return false; }
    int choose(const ChancePoint&) override {
        CHECK(false,"passive observer never forces a true chance choice");
        return 0;
    }
    void record_sample(const ChancePoint& p,int r) override {
        if (p.kind == ChanceSiteKind::Engine && p.rule_id == int(EngineChanceRule::CriticalHit)) outcomes.push_back({p,r});
    }
};

struct Hit { int accuracy,ticket,red; bool critical; bool operator==(const Hit&) const = default; };

Hit swing(auto& game,int slot,int denom) {
    auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    if (slot < 2) {
        check_native(move,498,{kRounds,slot == 0 ? 4 : 8});
        CHECK(move.id == (slot == 0 ? kQuarter : kEighth) && move.type == SkillType::Special && move.power == (slot == 0 ? 140 : 150) &&
                  move.accuracy == 95 && !move.must_hit && move.maxPP == 5 && move.priority == 0 && move.carryEffects.empty(),
              "real full reciprocal carrier retains native zero base crit, unforced accuracy and finite PP");
    } else {
        CHECK(move.id == kBasic && move.must_hit && move.effectBranches().empty() && move.maxPP == 20,"true follow-up has zero intrinsic effects and finite PP");
    }
    CHECK(move.critical_strike_rate == 0.0f,"actual original base crit is zero, so only live nominal rate can create a draw");
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp, round = ctx.roundCount;
    SbsRng witness(ctx.rng());
    const int accuracy = move.must_hit ? -1 : witness.next()%100;
    const bool hit = accuracy < move.accuracy;
    // The cast writes the rate at SKILL_EFFECT, after its own crit query.
    const int weight = slot == 2 && denom && hit ? 10000/denom : 0;
    const int ticket = weight ? witness.next()%10000 : -1;
    if (hit) witness.next();
    const bool critical = weight && ticket < weight;
    Samples samples;
    ctx.binary_chance_replay.emplace().weighted_resolver = &samples;
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    ctx.binary_chance_replay.reset();
    fresh_decision(ctx);
    CHECK_EQ(ctx.resolvedDamage.isCrit,critical,"498 copied real critical window produces the actual unforced critical result");
    CHECK_EQ(samples.outcomes.size(),std::size_t(weight > 0),"natural crit site appears only under an originally active rate and actual hit");
    if (weight) {
        const auto& [p,result] = samples.outcomes.front();
        CHECK((p.actor == kOwner && p.target == kFoe && p.subsite_id == 0 && p.draw == ChanceDraw::LegacyModulo &&
               p.options == std::vector<ChanceOption>{{1,std::uint32_t(weight)},{0,std::uint32_t(10000-weight)}} && result == int(critical)),
              "actual crit choice has exact original reciprocal weights and agrees with untouched natural ticket");
    }
    const int red = ctx.ws.raw_attack_damage[kOwner];
    CHECK(ctx.roundCount == round+1 && ctx.ws.crit_rate_add[kOwner] == (hit && denom ? 100.0f/denom : 0.0f) &&
              move.pp == pp-1 && hp-pet(ctx,kFoe).hp() == red && (red > 0) == hit && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "original exact crit workspace, finite PP, real red and RNG match positive, negative and missed cases");
    std::cout << "498: move=" << move.id << " accuracy=" << accuracy << " ticket=" << ticket << " weight=" << weight
              << " crit=" << critical << " red=" << red << std::endl;
    return {accuracy,ticket,red,critical};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),7u), direct(fixture(),7u), eighth(fixture(),7u), missed(fixture(),14u);
    const auto first = swing(mother,0,4), ref = swing(direct,0,4), lower = swing(eighth,1,8), miss = swing(missed,0,4);
    CHECK(first == ref && !first.critical && !lower.critical && first.ticket == -1 && lower.ticket == -1 &&
              first.accuracy == lower.accuracy && cursor(mother.context()) == cursor(eighth.context()) &&
              miss.accuracy == 98 && miss.ticket == -1 && !live(missed.context()),
          "original immediate rate write is after both carriers' own crit check, while natural miss writes no rate and consumes no crit");
    shape(eighth.context(),0,1);
    const auto low_roll = swing(eighth,2,8);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual opening critical creates the same real decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    shape(replay,0,0);
    parked.matches(replay,"genuine preceding red, non-default crit rate and live node survive clone admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !live(other),"genuine replacement loses prior active reciprocal window");
    const auto plain = swing(*sibling,2,0);
    CHECK(!plain.critical && plain.ticket == -1,"real reserve zero-base attack does not draw for crit");
    const Exact alternate(other);
    int real_crit = 0, ordinary = 0;
    for (int i=1; i<=kRounds; ++i) {
        const Exact before(direct.context());
        const auto next = swing(*fork,2,i < kRounds ? 4 : 0);
        if (i == 1) CHECK(next.ticket == 2276 && low_roll.ticket == next.ticket && next.critical && !low_roll.critical && next.red > low_roll.red,
                          "same actual next ticket and variance distinguish original 25 and 12.5 percent rates on identical direct attack");
        if (i < kRounds) {
            real_crit += int(next.critical);
            ordinary += int(!next.critical);
        }
        before.matches(direct.context(),"copied actual weighted picks and red cannot advance independent play");
        const auto expected = swing(direct,2,i < kRounds ? 4 : 0);
        CHECK(next == expected,"real subsequent weighted picks and exact physical damage reproduce");
        Exact(direct.context()).matches(replay,"actual HP, PP, stages, raw timers, timing buckets, RNG and tape agree");
        parked.matches(root,"copy continuing cannot advance original live critical window");
        alternate.matches(other,"real alternate reserve damage remains isolated");
    }
    CHECK(real_crit > 0 && ordinary > 0 && !live(replay) && live(root),"real window naturally produced both sampled outcomes before the exclusive end");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
