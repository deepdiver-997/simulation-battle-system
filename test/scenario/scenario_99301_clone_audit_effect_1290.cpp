// Full 25980 and 26272 retain their original stage and priority companions.
// Actual incoming pink establishes below-third and exact-half boundaries.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMax = 7200, kFull = 25980, kOther = 26272;
constexpr int kHalf = 28849, kFifth = 20343, kBasic = 10037;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kFull,kOther,kBasic,kBasic,kBasic};
    const auto own = scenario::make_pet(1,"actual low HP healer",party,230,220,kMax);
    const auto reserve = scenario::make_pet(1,"actual healthy healer replacement",party,230,220,kMax);
    const auto foe = scenario::make_pet(2,"actual lower-HP setup source",{kHalf,kFifth,kBasic,kBasic,kBasic},150,180,22000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void wound(auto& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[slot];
    const int denom = slot == 0 ? 2 : 5;
    check_native(move,28,{denom});
    CHECK(move.id == (slot == 0 ? kHalf : kFifth) && move.must_hit == (slot == 0) &&
              move.priority == (slot == 0 ? 1 : 0) && move.maxPP == (slot == 0 ? 2 : 20),
          "exact real pure pink carriers keep original aim, priority and finite PP");
    const int round = ctx.roundCount, hp = pet(ctx,kOwner).hp(), pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (!move.must_hit) witness.next();
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && hp-pet(ctx,kOwner).hp() == kMax/denom &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"authentic actual wound uses original fixed ratio and finite PP");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
               e.damage_kind == int(DamageKind::PERCENT_VALUE) && e.amount == kMax/denom;
    }),1,"previous wound comes from real native pink, never fixture-assigned HP");
}

struct Heal { int before,restored,fixed; bool operator==(const Heal&) const = default; };

Heal cast(auto& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const int cutoff = slot == 0 ? 3 : 2;
    const auto ids = std::array{slot == 0 ? 1283 : 962,1290,843};
    const auto args = std::array{std::vector{kOwner,kFoe,1},std::vector{kOwner,kFoe,1,cutoff},std::vector{kOwner,kFoe,2,2}};
    CHECK(move.id == (slot == 0 ? kFull : kOther) && move.type == SkillType::Attribute && move.must_hit &&
              move.maxPP == 5 && move.accuracy == 100 && move.priority == 0 && move.carryEffects.empty() && hit.size() == ids.size(),
          "complete original heal and fixed carriers preserve both original own-stage and later priority clauses");
    for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                         EffectFactory::is_clone_audited(hit[i].effect),"exact original native identities and argument ordering are intact");
    const int hp = pet(ctx,kOwner).hp(), foe_hp = pet(ctx,kFoe).hp(), pp = move.pp, round = ctx.roundCount;
    const auto before = std::to_array(ctx.ability_levels[kOwner]);
    const bool has_positive = std::ranges::any_of(before,[](int v) { return v > 0; });
    const auto rng = cursor(ctx);
    const auto from = ctx.tape_.samples().size();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int healed = pet(ctx,kOwner).hp()-hp;
    const int fixed = foe_hp-pet(ctx,kFoe).hp();
    CHECK_EQ(fixed,hp < kMax/cutoff ? healed : 0,"strict original threshold samples before healing and pays actual restored HP, not nominal max");
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && pet(ctx,kOwner).hp() == kMax && healed == kMax-hp &&
              ctx.ws.raw_attack_damage[kOwner] == 0 && cursor(ctx) == rng,"the intact native restorative Attribute pays no red and uses original finite PP and RNG");
    const int delta = slot == 0 ? (ctx.is_second_mover(kOwner) ? 1 : 2) : (has_positive ? 1 : 2);
    for (int s=0; s<6; ++s) CHECK_EQ(ctx.ability_levels[kOwner][s],std::min(6,before[s]+delta),
                                   "both original conditional all-stage companion routes really apply to the current caster");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == healed;
    }),int(healed > 0),"actual restored HP has a genuine heal event");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == fixed;
    }),int(fixed > 0),"actual conditional fixed amount has a separate native effect event");
    std::cout << "1290: original HP=" << hp << " healed=" << healed << " fixed=" << fixed << std::endl;
    return {hp,healed,fixed};
}

int strike(auto& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[2];
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp;
    SbsRng witness(ctx.rng());
    witness.next();
    submit(game,kOwner,Action::SelectSkill,2);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(move.id == kBasic && move.must_hit && move.effectBranches().empty() && pp-move.pp == 1 &&
              red > 0 && red == ctx.ws.raw_attack_damage[kOwner] && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual plain red uses original staked stages but does not repeat native heal or fixed loss");
    return red;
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), half(fixture(),1234u), full(fixture(),1234u);
    for (auto* g : {&mother,&direct,&half}) wound(*g,0);
    wound(mother,1);
    wound(direct,1);
    const auto first = cast(mother,0), ref = cast(direct,0), equality = cast(half,1), full_hp = cast(full,1);
    CHECK(first == ref && first.before == kMax*3/10 && first.fixed == first.restored && first.fixed == 5040 &&
              equality.before == kMax/2 && equality.restored == kMax/2 && equality.fixed == 0 && full_hp.restored == 0 && full_hp.fixed == 0,
          "true strict half equality, genuinely below-third and actual full HP distinguish original fixed and zero-heal paths");
    const auto& root = mother.context();
    const int target_hp = pet(root,kFoe).hp();
    const Exact parked(root);
    parked.matches(direct.context(),"independent original low-HP cast gives same true heal, fixed HP debit and companion state");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(pet(replay,kFoe).hp(),target_hp,"1290 clone retains the actual low-HP fixed restoration debit");
    parked.matches(replay,"actual original restorative HP, original live order and true stat history all survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && other.ability_levels[kOwner][0] == 0 && cursor(other) == cursor(root),"real swap removes old's staged support but doesn't create HP changes or new RNG");
    CHECK(cast(*sibling,1).fixed == 0,"actual healthy alternate caster can't repeat previous native heal-fixed debt");
    const Exact alternate(other);
    for (int i=0; i<2; ++i) {
        const Exact before(direct.context());
        const auto actual = i == 0 ? strike(*fork) : cast(*fork,1).fixed;
        if (i == 1) CHECK(actual == 0,"real repeated heal at full HP leaves earlier fixed history intact");
        before.matches(direct.context(),"copied native restoration cannot advance independent play");
        const auto expected = i == 0 ? strike(direct) : cast(direct,1).fixed;
        CHECK_EQ(actual,expected,"independent genuine actions produce the exact same real debt and ordinary damage");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, timing buckets, RNG and full tape agree");
        parked.matches(root,"actual cloned follow-up cannot revise original low-HP heal or fixed loss");
        alternate.matches(other,"true different healthy alternate caster remains isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
