// Full popular 24834 preserves its real fixed pulses and stat-drop ward.
// Original attack-only damage-limit ticket is exercised against genuine 766 CAP.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 790, kFull = 24834, kAttack = 36187;
constexpr int kBasic = 10037, kAccuracy = 20065, kCap = 17357;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kFull,kAttack,kBasic,kAccuracy,kBasic};
    const auto own = scenario::make_pet(1,"actual damage-limit grant holder",party,210,800,8000);
    const auto reserve = scenario::make_pet(1,"genuine fresh capped replacement",party,210,800,8000);
    const auto foe = scenario::make_pet(2,"genuine CAP effect holder",{kCap,kBasic,kBasic,kBasic,kBasic},150,180,12000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int grant(const BattleContext& ctx,int rounds) {
    int handle = -1;
    for (const auto& t : ctx.rule_center_.entries()) {
        if (t.source_effect_id != kEffect || ctx.rule_center_.is_expired(t,ctx.roundCount)) continue;
        CHECK(handle < 0 && t.category == RuleCategory::PENETRATE_ATTACK && t.source_owner == kOwner && t.target == kOwner &&
                  t.scope == EffectScope::ON_STAGE && t.remaining_counts == 0 && t.remaining_rounds == rounds && !t.condition &&
                  !t.pen_ignore_attack_immunity && t.pen_ignore_damage_limit && t.pen_level == 1 && t.source_id > 0,
              "exact original stage-local grant is only for damage limit, uses a real round window and has no opaque condition");
        handle = t.source_id;
    }
    return handle;
}

void boost(Source& game) {
    const auto& ctx = game.context();
    const auto& src = pet(ctx,kOwner).skills[3];
    check_native(src,4,{5,100,1});
    CHECK(src.id == kAccuracy && src.must_hit,"actual normal ability boost gives a genuine positive CAP prerequisite");
    const int pp = src.pp, round = ctx.roundCount;
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::SelectSkill,3);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pp-src.pp == 1 && ctx.ability_levels[kOwner][5] == 1 && cursor(ctx) == rng,
          "original genuine boost, not assigned state, survives to an actual next round");
}

void open(Source& game,bool casts) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const auto ids = std::array{60,47,kEffect};
    const auto args = std::array{std::vector{kOwner,kFoe,3,150},std::vector{kOwner,kFoe,4},std::vector{kOwner,kFoe,3}};
    CHECK(move.id == kFull && move.type == SkillType::Attribute && move.maxPP == 5 && move.must_hit && move.accuracy == 100 &&
              move.priority == 0 && move.carryEffects.empty() && hit.size() == ids.size(),"full popular original carrier keeps all three native clauses and true flags");
    for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                         EffectFactory::is_clone_audited(hit[i].effect),"native co-carrier order, actual winner and complete payload are preserved");
    const auto rng = cursor(ctx);
    const int pp = move.pp, round = ctx.roundCount;
    submit(game,kOwner,casts ? Action::SelectSkill : Action::Skip);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && pp-move.pp == int(casts) && cursor(ctx) == rng &&
              (grant(ctx,2) > 0) == casts &&
              ctx.is_immune(kOwner,ImmunityType::STAT_DROP,State::BATTLE_FIRST_SKILL_EFFECT) == casts,
          "successful whole native cast registers the original limit-only grant and intact companion ward");
}

struct Hit { int base,red,fixed; bool operator==(const Hit&) const = default; };

Hit test_hit(auto& game,Action own,int slot,bool arm_cap,bool pierce,bool fixed,bool miss=false) {
    const auto& ctx = game.context();
    const auto& caster = pet(ctx,kOwner);
    const auto& recipient = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : caster;
    const auto& foe = pet(ctx,kFoe);
    const auto& move = caster.skills[slot];
    const auto& cap = foe.skills[0];
    if (arm_cap) {
        check_native(cap,766,{3,200});
        CHECK(cap.id == kCap && cap.priority == 2 && !cap.must_hit && cap.maxPP == 20 && cap.accuracy == 100 &&
                  ctx.ability_levels[kOwner][5] == 1,"actual earlier CAP carrier has qualifying real boost and original natural aim");
    }
    if (own == Action::SelectSkill && slot == 1) {
        check_native(move,kEffect,{3});
        CHECK(move.id == kAttack && move.type == SkillType::Physical && move.maxPP == 5 && move.power == 140 && move.priority == 0 &&
                  !move.must_hit && move.accuracy == 95 && move.carryEffects.empty() && !move.penetration_flags.ignore_damage_limit,
              "actual original attack carrier needs the effect, not another static limit bypass");
    }
    if (own == Action::SelectSkill && slot == 2) CHECK(move.id == kBasic && move.must_hit && move.maxPP == 20 && move.effectBranches().empty() &&
                                                              !move.penetration_flags.ignore_damage_limit,"actual ordinary red has no independent penetration");
    const int pp = move.pp, foe_pp = cap.pp, round = ctx.roundCount, old_hp = caster.hp();
    const int hp = recipient.hp(), target_hp = foe.hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (arm_cap) {
        witness.next();
        witness.next();
    }
    if (own == Action::SelectSkill) {
        if (!move.must_hit) CHECK((witness.next()%100 >= move.accuracy) == miss,"authentic direct attack uses original 95 percent hit gate");
        if (!miss) witness.next();
    }
    submit(game,kOwner,own,slot);
    submit(game,kFoe,arm_cap ? Action::SelectSkill : Action::Skip);
    fresh_decision(ctx);
    const int base = ctx.ws.raw_attack_damage[kOwner], actual = target_hp-foe.hp(), tick = fixed ? 150 : 0;
    const int red = actual-tick;
    CHECK_EQ(red,pierce ? base : std::min(base,200),"790 copied limit-only grant bypasses the actual native red CAP");
    CHECK(ctx.roundCount == round+1 && hp-recipient.hp() == ctx.ws.raw_attack_damage[kFoe] &&
              (base > 0) == (own == Action::SelectSkill && !miss) && pp-move.pp == int(own == Action::SelectSkill) &&
              foe_pp-cap.pp == int(arm_cap) && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),
          "actual reciprocal damage, initial odds, real PP and natural RNG schedule are preserved");
    if (arm_cap) CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kOwner && e.stat_loss_kind == 0;
    }),1,"the original conditional CAP really removes the preceding live positive level");
    if (base > 0) CHECK(ctx.ws.attack_credential[kOwner].ignore_damage_limit == pierce && !ctx.ws.attack_credential[kOwner].ignore_attack_immunity,
                        "real original credential does not confer attack-immune piercing");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),int(base > 0),"actual normal debit and the independent fixed companion are not conflated");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == 150;
    }),int(fixed),"true companion fixed pulse is paid independently of CAP and ordinary red");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && caster.hp() == old_hp,
                                        "true new caster enters without changing prior member's old HP");
    std::cout << "790: round=" << round << " base=" << base << " red=" << red << " fixed=" << tick << std::endl;
    return {base,red,tick};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), empty(fixture(),1234u), attack(fixture(),1234u), missed(fixture(),14u);
    for (auto* g : {&mother,&direct,&empty,&attack}) boost(*g);
    open(mother,true);
    open(direct,true);
    open(empty,false);
    open(attack,false);
    test_hit(attack,Action::Skip,0,true,false,false);
    const auto genuine = test_hit(attack,Action::SelectSkill,1,false,true,false);
    const auto miss = test_hit(missed,Action::SelectSkill,1,false,false,false,true);
    CHECK(genuine.red > 200 && miss.red == 0 && grant(missed.context(),2) < 0,
          "authentic attack carrier bypasses same-round existing CAP and never sets the grant after a natural miss");
    const auto& root = mother.context();
    const int handle = grant(root,2);
    CHECK(handle > 0 && grant(direct.context(),2) == handle,"original arming produces a true still-live round-based ticket");
    const Exact parked(root);
    parked.matches(direct.context(),"complete original carrier effects are independently equal at the decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(grant(replay,2),handle,"clone retains the exact original limit-only live ticket identity");
    parked.matches(replay,"the actual complete prior fight and live grant survive clone admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    test_hit(*sibling,Action::SelectSkill,2,true,true,true);
    test_hit(*sibling,Action::ChoosePet,1,false,false,false);
    CHECK(grant(other,0) < 0,"true different caster removes the original stage-bound penetration");
    CHECK_EQ(test_hit(*sibling,Action::SelectSkill,2,false,false,false).red,200,"actual different substitute remains subject to genuine opposing CAP");
    const Exact alternate(other);
    for (int i=0; i<3; ++i) {
        const Exact before(direct.context());
        const auto actual = test_hit(*fork,Action::SelectSkill,2,i == 0,i == 0,i < 2);
        const auto unpierced = test_hit(empty,Action::SelectSkill,2,i == 0,false,false);
        CHECK(actual.base == unpierced.base && unpierced.red == 200 && (i == 0 ? actual.red > 200 : actual.red == 200),
              "the same actual RNG sees only live copied credential bypass; original CAP still clamps it after true expiry");
        if (i == 0) CHECK(std::ranges::any_of(replay.rule_center_.entries(),[&](const auto& t) {
            return t.source_id == handle && t.remaining_rounds == 1 && replay.rule_center_.is_expired(t,replay.roundCount);
        }),"original ticket remains stored at one remaining round but lookup already treats the legacy window as expired");
        before.matches(direct.context(),"actual red CAP bypass never advances independent control");
        const auto expected = test_hit(direct,Action::SelectSkill,2,i == 0,i == 0,i < 2);
        CHECK(actual == expected,"actual pierced and subsequently capped red agree in independent continuation");
        Exact(direct.context()).matches(replay,"actual HP, PP, levels, raw timers, buckets, RNG and tape match");
        parked.matches(root,"true copied damage cannot consume or expire the parked source ticket");
        alternate.matches(other,"the different genuinely capped branch is isolated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
