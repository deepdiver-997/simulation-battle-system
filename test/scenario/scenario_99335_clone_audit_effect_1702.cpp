// Whole 27655 retains its low-HP gains, true recovery and original voluntary-swap-only watcher.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1702, kFull = 27655, kFifth = 20343, kHalf = 28849, kBasic = 10037;
constexpr int kMax = 7200, kWounded = 1, kWhole = 2;

std::array<SeerRobot,2> fixture(bool lethal=false) {
    const auto bar = std::array{kFull,kBasic,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"actual voluntary swap source",bar,225,220,kMax);
    const auto first = scenario::make_pet(2,"real previously wounded reserve",bar,225,220,kMax);
    const auto second = scenario::make_pet(3,"real full-health reserve",bar,225,220,kMax);
    const auto foe = scenario::make_pet(4,"genuine independent wound source",{kFifth,kHalf,kBasic,kBasic,kBasic},150,lethal ? 28000 : 180,17200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,first,second,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int handle(const BattleContext& ctx) {
    int found = -1;
    for (const auto& [id,w] : ctx.event_center_.watchers()) {
        if (w.type != EventType::EVENT_SWAP || w.owner != kOwner) continue;
        CHECK(found < 0 && w.register_round == 5 && w.duration_rounds == 0 && !w.once && w.scope_ == WatcherScope::TEAM &&
                  w.source_effect_id == 0 && w.clone_copyable && w.fn,"native original permanent owned TEAM swap watcher metadata remain intact");
        found = id;
    }
    return found;
}

void wound(auto& game,int slot) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[slot];
    check_native(move,28,{slot == 0 ? 5 : 2});
    CHECK(move.id == (slot == 0 ? kFifth : kHalf) && move.must_hit == (slot == 1),"true preceding wound uses ordinary native flags and authentic slot");
    const int hp = pet(ctx,kOwner).hp(), pp = move.pp;
    SbsRng rng(ctx.rng());
    if (!move.must_hit) CHECK(rng.next()%100 < move.accuracy,"authentic wound naturally hits using unchanged ticket");
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill,slot);
    fresh_decision(ctx);
    CHECK(pp-move.pp == 1 && hp-pet(ctx,kOwner).hp() == kMax/(slot == 0 ? 5 : 2) && cursor(ctx) == std::pair(rng.state(),rng.draw_count()),
          "real preceding pure pink produces exact independent damage and finite PP use");
}

int change(auto& game,int slot) {
    const auto& ctx = game.context();
    const auto& incoming = ctx.seerRobot[kOwner].elfPets[slot];
    const auto& old = pet(ctx,kOwner);
    const int hp = incoming.hp(), outgoing_hp = old.hp();
    const auto rng = cursor(ctx);
    const auto from = ctx.tape_.samples().size();
    submit(game,kOwner,Action::ChoosePet,slot);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int healed = incoming.hp()-hp;
    CHECK(ctx.on_stage[kOwner] == slot && old.hp() == outgoing_hp && cursor(ctx) == rng,
          "actual voluntary swap targets exactly the new physical slot, preserving old HP and RNG");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) { return e.type == EventType::EVENT_SWAP && e.actor == kOwner; }),1,
             "real voluntary branch has its exact original native SWITCH event");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) { return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == healed; }),
             int(healed > 0),"actual healing or full HP clamp is measured from native events");
    return healed;
}

void setup(Source& game) {
    const auto& ctx = game.context();
    CHECK_EQ(change(game,kWounded),0,"native swap prior to registration cannot already heal");
    wound(game,0);
    CHECK_EQ(change(game,kOwner),0,"original wounded reserve is parked without the future listener");
    wound(game,1);
    wound(game,0);
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const auto ids = std::array{1397,1239,kEffect};
    const auto args = std::array{std::vector{kOwner,kFoe,1,2},std::vector{kOwner,kFoe,2,2},std::vector{kOwner,kFoe,200}};
    CHECK(ctx.roundCount == 5 && pet(ctx,kOwner).hp() == 2160 && ctx.seerRobot[kOwner].elfPets[kWounded].hp() == 5760,
          "actual native preceding actions park one wounded replacement and establish true low-health co-carrier input");
    CHECK(move.id == kFull && move.type == SkillType::Attribute && move.must_hit && move.accuracy == 95 && move.priority == 0 &&
              move.maxPP == 5 && hit.size() == ids.size(),"complete original carrier retains real natural metadata and all effects");
    for (std::size_t i=0; i<ids.size(); ++i) CHECK(hit[i].effect.id == ids[i] && hit[i].effect.args.owned_int_args == args[i] &&
                                                         EffectFactory::is_clone_audited(hit[i].effect),"preserve ordered complete native argument slices and genuine copy identities");
    const auto from = ctx.tape_.samples().size();
    const int foe_hp = pet(ctx,kFoe).hp();
    const auto rng = cursor(ctx);
    submit(game,kOwner,Action::SelectSkill);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == 6 && move.pp == 4 && pet(ctx,kOwner).hp() == 5760 && foe_hp-pet(ctx,kFoe).hp() == 3600 &&
              handle(ctx) >= 0 && cursor(ctx) == rng,"true 1239 recovery and equal original pink leave original caster wound and the independent new live swap watcher");
    for (int stat=0; stat<6; ++stat) CHECK_EQ(ctx.ability_levels[kOwner][stat],2,"actual 1397 genuine lower half boosts retain all six real increments");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::PERCENT_VALUE) && e.amount == 3600;
    }),1,"actual original 1239 is distinct from future swap recoveries");
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw timers and exact RNG match");
    }
};

void genuine_death_control() {
    Source death(fixture(true),1234u);
    setup(death);
    const auto& ctx = death.context();
    auto copy = death.clone();
    const auto& replay = copy->context();
    const int wounded_hp = replay.seerRobot[kOwner].elfPets[kWounded].hp();
    submit(*copy,kOwner,Action::Skip);
    submit(*copy,kFoe,Action::SelectSkill,2);
    CHECK(replay.currentState == State::CHOOSE_AFTER_DEATH && pet(replay,kOwner).hp() == 0 && handle(replay) >= 0,
          "a real lethal native attack reaches the separate actual replacement decision with the original listener still present");
    const auto from = replay.tape_.samples().size();
    submit(*copy,kOwner,Action::ChoosePet,kWounded);
    fresh_decision(replay);
    CHECK(replay.on_stage[kOwner] == kWounded && pet(replay,kOwner).hp() == wounded_hp && ctx.on_stage[kOwner] == kOwner,
          "actual forced death replacement is not an original voluntary heal, and the mother remains untouched");
    CHECK_EQ(count_events(replay,from,[](const auto& e) { return e.type == EventType::EVENT_SWAP && e.actor == kOwner; }),0,
             "real distinct death replacement must not emit the source of voluntary recovery");
}

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u);
    setup(mother);
    setup(direct);
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"exact prior wounded original replacement and independently cast full native holder agree");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    const int watcher = handle(replay);
    CHECK(watcher >= 0 && watcher == handle(root),"native live TEAM watcher preserves original exact handle across admission");
    parked.matches(replay,"actual cloned live swap watcher and prior co-carrier outcomes match independently");
    auto sibling = mother.clone();
    CHECK_EQ(change(*sibling,kWhole),0,"genuine different full-health selected replacement has no HP to restore");
    const Exact alternate(sibling->context());
    for (int slot : {kWounded,kOwner,kWounded}) {
        const Exact before(direct.context());
        const int actual = change(*fork,slot);
        CHECK_EQ(actual,200,"1702 copied genuine TEAM watcher heals the real selected injured replacement");
        before.matches(direct.context(),"advancing actual cloned voluntary change cannot advance independent original match");
        const int expected = change(direct,slot);
        CHECK_EQ(actual,expected,"same true voluntary action consumes no RNG and produces identical exact original healing");
        Exact(direct.context()).matches(replay,"actual roster HP, PP, timers, buckets, stages, RNG and full tape match");
        parked.matches(root,"actual cloned swaps cannot change original roster HP or live watcher context");
        alternate.matches(sibling->context(),"true independently selected full-health replacement remains isolated");
    }
    genuine_death_control();
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
