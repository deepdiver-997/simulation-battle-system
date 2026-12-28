// 99314: native Midiou move 35063 [841:4], using the clone-audit DB and engine.
// Basis: effect_info[841], 4945 learnable row, and the local J340 reference
// 346b50de (round the remaining cap upward); linked same-effect carrier:
// https://news.4399.com/gonglue/seer/tujian/938591.htm . Neither 9112 nor its
// old admission/golden is used. The standard real no-soul roster tests the
// full move only; actual factory-assembled Midiou is a separate rejection test.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 35063, kEffect = 841, kMidiou = 4945;
constexpr int kBasic = 10037, kWound = 28849, kShield = 5000;
constexpr unsigned kSeed = 1234;

const ElfPet& pet(const BattleContext& c, int side, int slot) { return c.seerRobot[side].elfPets[slot]; }
const ElfPet& pet(const BattleContext& c, int side) { return pet(c, side, c.on_stage[side]); }
int cap(const ElfPet& p) { return p.numericalBase[NumericalPropertyIndex::HP]; }
auto rng(const BattleContext& c) { return std::pair{c.rng().state(), c.rng().draw_count()}; }

struct Exact {
    Checkpoint view;
    decltype(rng(std::declval<const BattleContext&>())) cursor;
    explicit Exact(const BattleContext& c) : view(c), cursor(rng(c)) {}
    void matches(const BattleContext& c, const char* label) const {
        view.matches(c, label);
        CHECK(cursor == rng(c), label << ": RNG cursor differs");
    }
};

std::array<SeerRobot, 2> fixture(bool one_hp = false) {
    const auto caster = scenario::make_pet(1, "original move fixture", {kMove,kWound,kBasic,kBasic,kBasic}, 220,200,one_hp ? 1 : 8401);
    auto full = scenario::make_pet(2, "full target", {kBasic,kBasic,kBasic,kBasic,kBasic}, 160,180,one_hp ? 1 : 11203);
    auto reserve = scenario::make_pet(3, "wounded replacement", {kBasic,kBasic,kBasic,kBasic,kBasic}, 160,180,9603);
    // Identical standard red shields, not skill overrides; no pink shield
    // during the real 28849 wound setup. 35063 remains an unmodified attack.
    for (auto* p : {&full, &reserve}) p->shield_bank_.add(0,kShield,0,0);
    full.hood_bank_.add(0,300,0,0);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,empty,empty,empty,empty,empty}), SeerRobot({full,reserve,empty,empty,empty,empty})};
}

// fixture 走 make_pet 钉零口径；PetFactory::create_pet 的 actual 保留 12-25 DB 基础暴击 1/16。
void check_move(const Skills& move, float crit) {
    const auto& native = check_native(move,kEffect,{4});
    const auto& rows = move.rawEffectRecords();
    CHECK(rows.size() == 1 && rows[0].effect_id == kEffect && rows[0].effect_args_num == 1 && rows[0].args == std::vector<int>{4},
          "whole official move contains exactly the original 841:[4] and does not reconstruct a slice");
    CHECK(native.args.owned_int_args == (std::vector<int>{kOwner,kFoe,4}) && move.effectBranches().size() == 1 &&
              move.id == kMove && move.type == SkillType::Physical && move.element[0] == 42 && move.element[1] == 0 &&
              move.power == 130 && move.accuracy == 95 && !move.must_hit && move.critical_strike_rate == crit &&
              move.priority == 0 && move.maxPP == 10 && move.carryEffects.empty() &&
              move.arg_overrides_.empty() && move.disabled_.empty(), "full native 35063 accuracy, damage, PP and binding are intact");
}

void switch_target(auto& game, int slot) {
    const auto& c = game.context();
    const auto before = rng(c);
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::ChoosePet,slot);
    fresh_decision(c);
    CHECK(c.on_stage[kFoe] == slot && rng(c) == before,"real target switch uses no attack roll");
}

void prepare(Source& game) {
    const auto& c = game.context();
    switch_target(game,1);
    const auto& wound = pet(c,kOwner).skills[1];
    check_native(wound,28,{2});
    const int pp = wound.pp;
    const auto before = rng(c);
    submit(game,kOwner,Action::SelectSkill,1);
    submit(game,kFoe,Action::Skip);
    fresh_decision(c);
    CHECK(wound.pp == pp-1 && cap(pet(c,kFoe)) == 9603 && pet(c,kFoe).hp() == 4802 &&
              pet(c,kFoe).shield_bank_.total() == kShield && rng(c) == before,
          "original 28849 wounds only the reserve's current HP without affecting its cap/red shield/RNG");
    switch_target(game,0);
}

struct Hit {
    int ticket, red, own_cap, target_cap, target_hp;
    bool operator==(const Hit&) const = default;
};

Hit cast(auto& game, int own_after, int foe_after, int hp_after, bool miss = false) {
    const auto& c = game.context();
    const auto& own = pet(c,kOwner);
    const auto& foe = pet(c,kFoe);
    const auto& move = own.skills[0];
    check_move(move, 0.0f);
    const int pp = move.pp, own_hp = own.hp(), hp = foe.hp(), own_cap = cap(own), foe_cap = cap(foe);
    const int round = c.roundCount, shield = foe.shield_bank_.total(), hood = foe.hood_bank_.total();
    const int other_slot = 1-c.on_stage[kFoe], other_cap = cap(pet(c,kFoe,other_slot)), other_hp = pet(c,kFoe,other_slot).hp();
    const auto from = c.tape_.samples().size();
    SbsRng witness(c.rng());
    const int ticket = witness.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"native 95% hit gate, not forced-hit");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,0);
    submit(game,kFoe,Action::Skip);
    fresh_decision(c);
    CHECK(c.roundCount == round+1 && move.pp == pp-1 && rng(c) == std::pair(witness.state(),witness.draw_count()),
          "native hit/miss keeps finite PP and the exact RNG draw count");
    const int red = shield-foe.shield_bank_.total();
    CHECK((miss ? red == 0 : red > 0) && red == c.ws.raw_attack_damage[kOwner] && foe.hood_bank_.total() == hood,
          "only the native red charge debits the shield; 841 does not debit the shield or the hood");
    CHECK_EQ(cap(own),own_after,"841 exact native caster cap");
    CHECK_EQ(cap(foe),foe_after,"841 exact native current target cap");
    CHECK(own.hp() == std::min(own_hp,own_after) && foe.hp() == hp_after && hp_after == std::min(hp,foe_after) &&
              own.hp() > 0 && foe.hp() > 0 && cap(pet(c,kFoe,other_slot)) == other_cap && pet(c,kFoe,other_slot).hp() == other_hp,
          "841 only clamps HP above the new cap; no additional loss, faint or off-stage cap change");
    CHECK_EQ(count_events(c,from,[](const auto& e) {
        return e.type == EventType::EVENT_DEATH || e.type == EventType::EVENT_OPPONENT_DEFEATED ||
               e.type == EventType::EVENT_VANISH || e.type == EventType::EVENT_HP_EXHAUSTED ||
               e.type == EventType::EVENT_HP_TO_ZERO || e.type == EventType::EVENT_TAKE_DAMAGE ||
               e.type == EventType::EVENT_TAKE_PINK_DAMAGE;
    }),0,"changing the cap emits no paid damage, defeat, death or vanish");
    const auto& samples = c.tape_.samples();
    const auto changed = std::find_if(samples.begin()+from,samples.end(),[&](const auto& s) {
        return s.max_hp[kOwner] != own_cap || s.max_hp[kFoe] != foe_cap;
    });
    if (own_cap != own_after || foe_cap != foe_after) {
        CHECK(changed != samples.end() && changed->state == int(State::BATTLE_FIRST_SKILL_EFFECT) &&
                  changed->max_hp[kOwner] == own_after && changed->max_hp[kFoe] == foe_after,
              "both caps change at the same real skill-effect timing, not at red settlement");
    } else {
        CHECK(changed == samples.end(),"a genuine miss or a 1 HP cap never changes either cap");
    }
    std::cout << "841 cast round=" << round << " slot=" << c.on_stage[kFoe] << " ticket=" << ticket << " red_absorbed=" << red
              << " caps=" << own_cap << ':' << foe_cap << "->" << cap(own) << ':' << cap(foe)
              << " hp=" << own.hp() << ':' << foe.hp() << " pp=" << move.pp << " rng_draws=" << c.rng().draw_count() << std::endl;
    return {ticket,red,cap(own),cap(foe),foe.hp()};
}

void skill_audit() {
    Source mother(fixture(),kSeed), independent(fixture(),kSeed), independent_switch(fixture(),kSeed);
    for (auto* game : {&mother,&independent,&independent_switch}) prepare(*game);
    const int cap_before_841 = cap(pet(mother.context(),kFoe));
    CHECK_EQ(cap_before_841,11203,"capture actual full target cap before the first 35063");
    const auto first = cast(mother,6301,8403,8403);
    CHECK(first == cast(independent,6301,8403,8403) && first == cast(independent_switch,6301,8403,8403),
          "independent seeds reach the same native first hit");
    const auto& parent = mother.context();
    const Exact parked(parent);
    parked.matches(independent.context(),"independent identical decision before cloning");
    parked.matches(independent_switch.context(),"independent switched-route reference starts at the same decision");
    auto same = mother.clone();
    auto other = mother.clone();
    const auto& same_ctx = same->context();
    const auto& other_ctx = other->context();
    // Clone-only MUT anchor: restore just this copied target cap to cap_before_841.
    CHECK_EQ(cap(pet(same_ctx,kFoe)),8403,"841 clone retains the actual reduced active target cap");
    parked.matches(same_ctx,"same-target fork exactly retains native HP, PP and event tape");
    parked.matches(other_ctx,"different-target fork also starts identical");

    switch_target(*other,1);
    const auto replacement_hit = cast(*other,4726,7203,4802);
    parked.matches(independent_switch.context(),"switched clone cannot advance its independent reference");
    switch_target(independent_switch,1);
    CHECK(replacement_hit == cast(independent_switch,4726,7203,4802),"switched clone matches the independent native continuation");
    Exact(independent_switch.context()).matches(other_ctx,"switched clone full state, event tape and RNG");
    CHECK_EQ(cap(pet(other_ctx,kFoe,0)),8403,"wounded replacement leaves previously reduced target's cap parked");
    const Exact other_parked(other_ctx);

    const std::array<std::array<int,3>,2> expected{{{4726,6303,6303},{3545,4728,4728}}};
    for (const auto& [own,foe,hp] : expected) {
        const Exact before(independent.context());
        const auto actual = cast(*same,own,foe,hp);
        if (own == 4726) {
            CHECK(actual.ticket == replacement_hit.ticket && actual.red == replacement_hit.red &&
                      actual.target_cap != replacement_hit.target_cap && actual.target_hp != replacement_hit.target_hp,
                  "same ticket and shielded red distinguish the full and wounded targets solely in cap/HP result");
        }
        before.matches(independent.context(),"copied continuation cannot advance independent reference");
        CHECK(actual == cast(independent,own,foe,hp),"each copied cast matches the independent native continuation");
        Exact(independent.context()).matches(same_ctx,"same-target clone full state, event tape and RNG");
        parked.matches(parent,"parent remains at genuine post-841 decision");
        other_parked.matches(other_ctx,"switched sibling stays isolated");
    }
}

void actual_midiou_rejects() {
    BattlePetMessage req;
    req.pet_id = kMidiou;
    req.chosen_skills_id = {kMove,10006,10511,10623,11401};
    const auto actual = PetFactory::create_pet(req); // no trust-bar, disables, soul edits or overrides
    CHECK(actual.id == kMidiou && actual.soulMark.id == 1383 && actual.soulMark.monster_id == kMidiou &&
              actual.soulMark.has_program_ && actual.soulMark.program_.size() == 2 &&
              actual.soulMark.args.owned_int_args == (std::vector<int>{0,50,500,0,50,500,0,1}),
          "factory preserves the original active Midiou soul program with real DB payload");
    const auto empty = PetFactory::create_empty_pet();
    auto robots = fixture();
    robots[kOwner] = SeerRobot({actual,empty,empty,empty,empty,empty});
    Source live(robots,kSeed);
    const auto& c = live.context();
    check_move(pet(c,kOwner).skills[0], 6.25f);
    const auto reject = [&] {
        std::lock_guard lock(live.context().run_mutex);
        const auto state = c.getFullStateJson();
        const auto samples = c.tape_.samples();
        const auto cursor = rng(c);
        std::string error;
        auto branch = BattleClone::owned_at_decision(live.context(),error);
        CHECK(!branch && (error == "pet 0:0 has unverified soul mark or arguments" ||
              error.starts_with("pet 0:0 soulmark_storage[1383]: unverified payload")),
              "real Midiou remains fail-closed on its original soul: " << error);
        CHECK(c.getFullStateJson() == state && c.tape_.samples() == samples && rng(c) == cursor,
              "failed authentic admission leaves the live decision unchanged");
        std::cout << "4945 original soul 1383 clone rejected round=" << c.roundCount << ": " << error << std::endl;
    };
    reject();
    const int own = cap(pet(c,kOwner)), foe = cap(pet(c,kFoe));
    CHECK(SbsRng(c.rng()).next()%100 < 95,"authentic original attack uses a natural landed ticket");
    submit(live,kOwner,Action::SelectSkill);
    submit(live,kFoe,Action::Skip);
    fresh_decision(c);
    CHECK(cap(pet(c,kOwner)) == own-own/4 && cap(pet(c,kFoe)) == foe-foe/4 && pet(c,kOwner).skills[0].pp == 9,
          "authentic Midiou executes the original skill in live FSM without becoming clone-admissible");
    std::cout << "4945 live 35063 caps=" << own << ':' << foe << "->" << cap(pet(c,kOwner)) << ':' << cap(pet(c,kFoe)) << std::endl;
    reject();
}
}

int main(int,char** argv) {
    load_data(argv);
    skill_audit();
    Source miss(fixture(),14u), low(fixture(true),kSeed);
    CHECK_EQ(cast(miss,8401,11203,11203,true).ticket,98,"genuine original miss pays PP without changing any cap");
    CHECK(cast(low,1,1,1).red > 0,"both live creatures remain at 1 HP even on a real landed hit (red absorbed)");
    actual_midiou_rejects();
}
