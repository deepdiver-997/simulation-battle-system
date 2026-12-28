// Real 19282 reduces both categories; original 16384 reduces only Special
// by 25%. Their bounded priority-time node does not reduce fixed damage.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kAll = 19282, kOnlySpecial = 16384, kPhysical = 10037, kSpecial = 10013, kMixed = 19781;
constexpr State kTiming = State::BATTLE_FIRST_MOVE_RIGHT;

std::array<SeerRobot,2> fixture(bool slower=false) {
    const auto moves = std::array{kAll,kOnlySpecial,kPhysical,kSpecial,kPhysical};
    const auto caster = scenario::make_pet(1,"filtered red-reduce caster",moves,200,220,7300);
    const auto replacement = scenario::make_pet(2,"filtered red-reduce reserve",moves,190,220,7300);
    const auto foe = scenario::make_pet(3,"filtered red-reduce probe",{kPhysical,kSpecial,kMixed,kPhysical,kPhysical},slower ? 250 : 140,180,7300);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,replacement,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* live(const BattleContext& ctx) {
    for (const auto& [key,n] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (n.source_id_ == 599 && n.valid_id_ == ctx.round_effect_valid_id[kOwner] && !n.isExpired(ctx.roundCount)) return &n;
    }
    return nullptr;
}

void shape(const BattleContext& ctx,int start) {
    const auto* n = live(ctx);
    CHECK(n && n->getRegisteredRound() == start && n->getDurationRounds() == 3 && n->getTriggerState() == kTiming &&
              n->owner() == kOwner && n->scope_ == EffectScope::ON_STAGE && !n->once_,"actual persistent 599 node retains original timing, scope and duration");
    const auto& e = *n->getEffect();
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect;
    CHECK((e.id == 599 && e.logic == cast.logic && e.args.owned_int_args == std::vector{kOwner,kFoe,3,2,50} &&
           e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5} &&
           EffectFactory::is_clone_audited(e) && !e.args.extra),"real persistent all-category native tick retains the exact owned data and audited function identity");
}

struct Hit { int raw,red,pink; bool operator==(const Hit&) const = default; };

Hit take(auto& game,Action own,int slot,int foe_slot,int percent,bool second=false,bool miss=false) {
    const auto& ctx = game.context();
    const auto& previous = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[slot] : previous;
    const auto& selected = previous.skills[slot];
    const auto& attack = pet(ctx,kFoe).skills[foe_slot];
    if (own == Action::SelectSkill) {
        if (slot == 0) check_native(selected,599,{3,2,50});
        else check_native(selected,599,{1,1,25});
        CHECK(selected.id == (slot == 0 ? kAll : kOnlySpecial) && selected.type == (slot == 0 ? SkillType::Special : SkillType::Physical) &&
                  selected.power == (slot == 0 ? 120 : 150) && selected.maxPP == (slot == 0 ? 10 : 5) && !selected.must_hit &&
                  selected.priority == 0 && selected.accuracy == 95 && selected.carryEffects.empty(),"true intact native carriers preserve the original distinct category parameters and accuracy");
    }
    if (foe_slot == 2) check_native(attack,93,{100,250});
    CHECK(attack.type == (foe_slot == 0 ? SkillType::Physical : SkillType::Special),"original incoming attack is from the true indicated category");
    const int hp = target.hp(), old_hp = previous.hp(), pp = selected.pp, opp_pp = attack.pp, round = ctx.roundCount;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    auto incoming = [&] {
        if (!attack.must_hit) CHECK(witness.next()%100 < attack.accuracy,"real opponent naturally lands the original skill");
        witness.next();
    };
    if (second) incoming();
    if (own == Action::SelectSkill) {
        CHECK((witness.next()%100 >= selected.accuracy) == miss,"actual original carrier lands or misses naturally");
        if (!miss) witness.next();
    }
    if (!second) incoming();
    submit(game,kOwner,own,slot);
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    const int raw = ctx.ws.guard_detect_damage[kOwner], pink = foe_slot == 2 ? 250 : 0;
    const int red = raw*(100-percent)/100;
    CHECK_EQ(hp-target.hp()-pink,red,"599 copied category reduction reduces the genuine red HP debit by the original percentage");
    CHECK(raw > 0 && ctx.ws.guard_detect_happened[kOwner] && ctx.ws.damage_reduce_mul[kOwner][0] == percent &&
              ctx.roundCount == round+1 && selected.pp == pp-int(own == Action::SelectSkill) && attack.pp == opp_pp-1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual guard-detect red, category slot, real finite PP and untouched draws match");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == slot && previous.hp() == old_hp,"actual switch puts independent damage on the new pet only");
    if (own == Action::SelectSkill) CHECK(ctx.is_second_mover(kOwner) == second && (ctx.ws.raw_attack_damage[kOwner] == 0) == miss,
                                          "the real carrier retained natural red and genuine combat order");
    for (auto kind : {DamageKind::NORMAL,DamageKind::FIXED}) {
        CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
            return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kFoe && e.target == kOwner &&
                   e.damage_kind == int(kind) && e.amount == (kind == DamageKind::NORMAL ? red : pink);
        }),int(kind == DamageKind::NORMAL || pink > 0),"incoming red and fixed remain actual separate amounts");
    }
    std::cout << "599: round=" << round << " incoming=" << attack.id << " raw=" << raw << " red=" << red << " fixed=" << pink
              << " percent=" << percent << std::endl;
    return {raw,red,pink};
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), special(fixture(),1234u), physical(fixture(),1234u),
        missed(fixture(),14u), slower(fixture(true),1234u);
    const auto first = take(mother,Action::SelectSkill,0,0,50), independent = take(direct,Action::SelectSkill,0,0,50);
    const auto filtered = take(special,Action::SelectSkill,1,1,25), rejected = take(physical,Action::SelectSkill,1,0,0);
    take(missed,Action::SelectSkill,0,0,0,false,true);
    take(slower,Action::SelectSkill,0,0,0,true);
    shape(slower.context(),1);
    take(slower,Action::Skip,0,0,50);
    CHECK(first == independent && first.raw == rejected.raw && filtered.red < filtered.raw && rejected.red == rejected.raw && !live(missed.context()),
          "real 25 percent special-only, actual 50 percent all-category, true later-mover shift and natural miss are distinct");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"actual first reduced red and original window reach identical decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    shape(replay,0);
    parked.matches(replay,"admitted genuine reduction branch retains actual previous loss and live future node");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto alternate_hit = take(*sibling,Action::ChoosePet,1,1,0);
    CHECK(!live(other),"genuine caster switch cancels old original bounded window");
    const Exact alternate(other);
    for (const auto [slot,percent] : std::array{std::pair{1,50},std::pair{2,50},std::pair{0,0}}) {
        const Exact before(direct.context());
        const auto next = take(*fork,Action::Skip,0,slot,percent);
        if (slot == 1) CHECK(next.raw == alternate_hit.raw && next.red < alternate_hit.red && cursor(replay) == cursor(other),
                             "genuine switched recipient takes full special with the same raw draw");
        before.matches(direct.context(),"copied real attacks cannot advance independent play");
        const auto control = take(direct,Action::Skip,0,slot,percent);
        CHECK(next == control,"same real native choices reproduce exact raw red, applied red and fixed");
        Exact(direct.context()).matches(replay,"continued actual HP, PP, stages, buckets, raw timers, RNG and tape agree");
        parked.matches(root,"real continuing red reduction remains isolated from the source");
        alternate.matches(other,"true replacement's real received damage remains isolated");
    }
    CHECK(!live(replay) && live(root),"true original exclusive expiration does not alter the parked clone source");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
