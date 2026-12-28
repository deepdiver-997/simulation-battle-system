// Real 20476 [42:3,5] naturally samples the longer window. Fixed 20006
// [42:1,1] is an authentic one-draw control; 10269 supplies genuine electric red.
#include "clone_audit_stored_checkpoint.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kWindow = 20476, kShort = 20006, kElectric = 10269, kBasic = 10037, kFast = 11043;
constexpr int kKey = 1000420000, kPower = 75;
constexpr State kFirst = State::BATTLE_FIRST_SKILL_EFFECT, kSecond = State::BATTLE_SECOND_SKILL_EFFECT;
constexpr unsigned kSeed = 2u;

std::array<SeerRobot,2> fixture() {
    const std::array<int,5> moves{kWindow,kElectric,kBasic,kShort,kBasic};
    const auto owner = scenario::make_pet(1,"electric window caster",moves,200,170,6200);
    const auto reserve = scenario::make_pet(2,"electric window reserve",moves,200,170,6300);
    const auto foe = scenario::make_pet(3,"electric window probe",{kFast,kBasic,kBasic,kBasic,kBasic},140,150,8700);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void turn(auto& game,Action own,int slot,Action foe=Action::Skip) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,slot);
    submit(game,kFoe,foe);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"actual chosen actions advance exactly one real round");
}

const ContinuousEffect* node_at(const BattleContext& ctx,State timing) {
    for (const auto& [key,node] : ctx.skills_effects.at(timing,kOwner)) {
        if (node.source_id_ == 42) return &node;
    }
    return nullptr;
}

void live(const BattleContext& ctx,int opened,int rounds) {
    for (const auto timing : {kFirst,kSecond}) {
        const auto* node = node_at(ctx,timing);
        CHECK(node && node->getTriggerState() == timing && node->owner() == kOwner && node->scope_ == EffectScope::ON_STAGE &&
                  node->valid_id_ == ctx.round_effect_valid_id[kOwner] && node->getRegisteredRound() == opened &&
                  node->getDurationRounds() == rounds && !node->isExpired(ctx.roundCount) && !node->once_,
              "original two action slots retain exact source, epoch, sampled lifespan and scope");
        const auto& e = *node->getEffect();
        const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT).front().effect;
        CHECK((e.id == 42 && e.logic == cast.logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner,5,2} && e.args.owned_vec_offsets == std::vector{0} &&
               e.args.owned_vec_sizes == std::vector{3}),"both original owned electric transfer payloads use the registered function");
    }
}

int open(Source& game,bool short_window=false) {
    const auto& ctx = game.context();
    const int slot = short_window ? 3 : 0;
    const auto& move = pet(ctx,kOwner).skills[slot];
    const int lo = short_window ? 1 : 3, hi = short_window ? 1 : 5;
    check_native(move,42,{lo,hi});
    CHECK(move.id == (short_window ? kShort : kWindow) && move.type == SkillType::Attribute && move.must_hit &&
              move.accuracy == 100 && move.maxPP == (short_window ? 20 : 10) && move.priority == 0 && move.carryEffects.empty(),
          "both fully assembled original casts preserve durations, must-hit and finite PP");
    const int pp = move.pp, round = ctx.roundCount;
    SbsRng witness(ctx.rng());
    const int rolls = lo+witness.next()%(hi-lo+1);
    turn(game,Action::SelectSkill,slot);
    CHECK(move.pp == pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              battle_int_slot(ctx,kKey) == lo && battle_int_slot(ctx,kKey+1) == hi && battle_int_slot(ctx,kKey+2) == rolls &&
              battle_int_slot(ctx,kKey+5) == 1 && !battle_int_slot(ctx,kKey+3) && !battle_int_slot(ctx,kKey+4),
          "actual original range consumes one natural draw even if degenerate; Attribute doesn't boost itself");
    CHECK_EQ(rolls,short_window ? 1 : 5,"genuine fixed seed produces the intended sampled window length");
    if (!short_window) live(ctx,round,rolls);
    return rolls;
}

struct Hit { int initial, final_variance, power, red; bool operator==(const Hit&) const = default; };

Hit attack(auto& game,int slot,bool boosted,bool second=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& quick = pet(ctx,kFoe).skills[0];
    CHECK(move.id == (slot == 1 ? kElectric : kBasic) && move.must_hit && move.effectBranches().empty() &&
              move.critical_strike_rate == 0.0f && ((move.element[0] == 5 || move.element[1] == 5) == (slot == 1)),
          "selected genuine electric or non-electric attack uses its actual immutable type, power and must-hit");
    if (second) CHECK(quick.id == kFast && quick.priority == 1 && quick.must_hit && quick.effectBranches().empty(),
                      "real opposing positive-priority skill actually puts this selected electric hit second");
    const int hp = pet(ctx,kFoe).hp(), own_hp = pet(ctx,kOwner).hp(), pp = move.pp, fast_pp = quick.pp;
    const int previous = battle_int_slot(ctx,kKey+4).value_or(0);
    const auto power_history = battle_int_slot(ctx,kKey+3);
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (second) (void)witness.next();
    const int initial = 217+witness.next()%39;
    const int final_variance = boosted ? 217+witness.next()%39 : initial;
    turn(game,Action::SelectSkill,slot,second ? Action::SelectSkill : Action::Skip);
    const int red = hp-pet(ctx,kFoe).hp();
    const int power = ctx.ws.skill_power_view[kOwner].value;
    CHECK_EQ(power,move.power*(boosted ? 2 : 1),"42 copied electric timing node doubles the real selected power only in its slot");
    CHECK(move.pp == pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              quick.pp == fast_pp-int(second) && red == ctx.ws.raw_attack_damage[kOwner] && red > 0,
          "actual finite PP and one or two real red variances are conserved");
    if (second) CHECK(ctx.is_second_mover(kOwner) && pet(ctx,kOwner).hp() < own_hp,
                      "the actual fast opposing attack precedes the second-slot electric attack");
    CHECK(battle_int_slot(ctx,kKey+4).value_or(0) == previous+int(boosted) &&
              battle_int_slot(ctx,kKey+3) == (boosted ? std::optional<int>(power) : power_history),
          "only a genuine electric boost increments the typed-use history or changes last boosted power");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe &&
               e.damage_kind == int(DamageKind::NORMAL) && e.amount == red;
    }),1,"actual HP and recorded red verify the real power rewrite result");
    std::cout << "42: round=" << ctx.roundCount-1 << " slot=" << ctx.on_stage[kOwner] << " move=" << move.id << " second=" << second
              << " power=" << power << " red=" << red << std::endl;
    return {initial,final_variance,power,red};
}

struct Exact {
    StoredCheckpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round,label << ": actual raw timers differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed), short_window(fixture(),kSeed);
    const int opened = mother.context().roundCount;
    const int rounds = open(mother), independent = open(direct), short_rounds = open(short_window,true);
    CHECK(rounds == independent && short_rounds == 1 && cursor(mother.context()) == cursor(short_window.context()),
          "genuine window lengths differ despite equal original one-draw cursor");
    const auto first = attack(mother,1,true), normal = attack(short_window,1,false);
    CHECK(first == attack(direct,1,true) && first.initial == normal.initial && first.power == 2*kPower &&
              normal.power == kPower && first.red > normal.red,"real long live electric hit doubles power; naturally expired real short version does not");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent actual sampled window and first boost yield the same legal decision");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::ChoosePet,1);
    attack(*sibling,1,false);
    CHECK(other.on_stage[kOwner] == 1 && battle_int_slot(other,kKey+4) == 1,"real switch preserves prior recorded use but invalidates both original stage windows");
    const Exact alternate(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    live(replay,opened,rounds);
    parked.matches(replay,"actual sampled window, real boosted count, PP, RNG and tape survive cloning");
    struct Lane { int slot; bool boosted, second; };
    for (const auto [slot,boosted,second] : {Lane{2,false,false},Lane{1,true,true},Lane{1,true,false},Lane{1,false,false}}) {
        const Exact before(direct.context());
        const auto actual = attack(*fork,slot,boosted,second);
        before.matches(direct.context(),"actual replay input cannot advance independent straight play");
        CHECK(actual == attack(direct,slot,boosted,second),"matching original move elements and turn order reproduce real output");
        Exact(direct.context()).matches(replay,"matching original HP, PP, abilities, raw timers, storage, timing buckets, RNG and tape");
        parked.matches(root,"continued play cannot consume the original sampled rest of the window");
        alternate.matches(other,"continued play cannot change the actual swapped stage scope");
    }
    CHECK_EQ(battle_int_slot(replay,kKey+4).value_or(0),3,"exact three genuine electric boosts occurred across both action slots before expiry");
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
