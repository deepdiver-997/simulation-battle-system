// Real 25287 [191,693,1089:3,2] monitors the actual opponent's attack.
// The original draws discard duplicate anomaly IDs before the real application.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 25287, kBuff = 20010, kBasic = 10037;
constexpr int kPoison = int(AbnormalStatusId::Poison), kBurn = int(AbnormalStatusId::Burn), kFrost = int(AbnormalStatusId::Frostbite);
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION, kSecond = State::BATTLE_SECOND_AFTER_ACTION;
constexpr unsigned kSeed = 44u;

std::array<SeerRobot,2> fixture() {
    const auto owner = scenario::make_pet(1,"opponent action caster",{kMove,kBuff,kBasic,kBasic,kBasic},200,180,7400);
    const std::array<int,5> moves{kBasic,kBuff,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(2,"monitored attacker",moves,140,180,8500);
    const auto reserve = scenario::make_pet(3,"unmonitored reserve",moves,140,180,8800);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,empty,empty,empty,empty,empty}),SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int raw(const BattleContext& ctx,int id) { return ctx.abnormal_status_end_round[kFoe][id]; }

const ContinuousEffect* node_at(const BattleContext& ctx,State timing) {
    for (const auto& [key,node] : ctx.skills_effects.at(timing,kFoe)) {
        if (node.source_id_ == 1089) return &node;
    }
    return nullptr;
}

void live(const BattleContext& ctx,int start) {
    for (const auto timing : {kFirst,kSecond}) {
        const auto* node = node_at(ctx,timing);
        CHECK(node && node->getTriggerState() == timing && node->owner() == kFoe && node->scope_ == EffectScope::ON_STAGE &&
                  node->valid_id_ == ctx.round_effect_valid_id[kFoe] && node->getRegisteredRound() == start &&
                  node->getDurationRounds() == 3 && !node->isExpired(ctx.roundCount) && !node->once_,
              "both original windows are bound to the actual monitored opponent, with their original epoch and start");
        const auto& e = *node->getEffect();
        const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[2].effect;
        CHECK((e.id == 1089 && e.logic == cast.logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
               e.args.owned_int_args == std::vector{kOwner,kFoe,2,0} && e.args.owned_vec_offsets == std::vector{0} &&
               e.args.owned_vec_sizes == std::vector{4}),"original two-anomaly payload and owner remain intact with self-owned function identity");
    }
}

void turn(auto& game,Action own,int own_slot,Action foe,int foe_slot) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"real submitted inputs advance one complete round");
}

int open(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const std::array ids {191,693,1089};
    const std::array args {std::vector{kOwner,kFoe,4},std::vector{kOwner,kFoe,2,150},std::vector{kOwner,kFoe,3,2}};
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && move.must_hit && move.priority == 0 &&
              move.maxPP == 5 && move.carryEffects.empty() && hit.size() == ids.size(),"keep complete original attribute and actual finite PP");
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && !e.args.extra &&
                  EffectFactory::is_clone_audited(e) && !Skills::is_parsed_unit_effect(e),"all authentic native clauses remain in DB order");
    }
    check_native(pet(ctx,kFoe).skills[1],4,{0,100,2});
    const auto rng = cursor(ctx);
    const int round = ctx.roundCount;
    turn(game,Action::SelectSkill,0,Action::SelectSkill,1);
    CHECK(move.pp == 4 && ctx.is_second_mover(kFoe) && cursor(ctx) == rng && ctx.ability_levels[kFoe][0] == 2,
          "real opening Attribute choices arm a monitored-side window without an attack or random status");
    live(ctx,round+1);
    return round+1;
}

struct Outcome { std::vector<int> tickets, applied; int red; bool operator==(const Outcome&) const = default; };

Outcome impact(auto& game,bool active,bool attribute=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[attribute ? 1 : 0];
    const int round = ctx.roundCount, pp = move.pp, own_hp = pet(ctx,kOwner).hp();
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    std::vector<int> tickets, expected;
    if (!attribute) (void)witness.next();
    if (active) {
        CHECK(!attribute,"real qualifying choice is an actual attack skill");
        while (expected.size() < 2) {
            const int kind = witness.next()%10;
            tickets.push_back(kind);
            if (std::ranges::find(expected,kind) == expected.end()) expected.push_back(kind);
        }
    }
    turn(game,Action::SelectSkill,1,Action::SelectSkill,attribute ? 1 : 0);
    CHECK(ctx.is_second_mover(kFoe) && move.id == (attribute ? kBuff : kBasic) && move.pp == pp-1,
          "original real foe skill pays finite PP and has the expected execution side");
    std::vector<int> actual;
    for (std::size_t i=from; i<ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (e.type != EventType::EVENT_ANOMALY_APPLIED || e.actor != kOwner || e.target != kFoe) continue;
            CHECK_EQ(sample.state,int(kSecond),"actual 1089 attachments occur at the real monitored attack's action end");
            actual.push_back(e.amount);
        }
    }
    CHECK(actual == expected,"1089 cloned second-action node emits the exact actual distinct sampled anomalies");
    const int red = own_hp-pet(ctx,kOwner).hp();
    CHECK(cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              (attribute ? red == 0 : (red > 0 && red == ctx.ws.raw_attack_damage[kFoe])),
          "all original natural draws, including discarded duplicate tickets, match actual damage and attachment");
    for (int kind : actual) CHECK_EQ(raw(ctx,kind),round+2,"the genuine applied anomaly has its original absolute timer");
    std::cout << "1089: round=" << round << " target=" << ctx.on_stage[kFoe] << " red=" << red << " tickets=";
    for (int kind : tickets) std::cout << kind;
    std::cout << " applied=";
    for (int kind : actual) std::cout << kind;
    std::cout << std::endl;
    return {std::move(tickets),std::move(actual),red};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": actual raw timers and RNG differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed);
    const int start = open(mother), straight = open(direct);
    CHECK_EQ(start,straight,"actual independent original openings arm the same monitored-stage window");
    const auto first = impact(mother,true);
    CHECK((first == impact(direct,true) && first.tickets == std::vector{kPoison,kPoison,kBurn} &&
           first.applied == std::vector{kPoison,kBurn}),"natural duplicate is drawn but not applied; both distinct original statuses are live before clone");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent real attack and unique native samples reach the same decision");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    turn(*sibling,Action::Skip,0,Action::ChoosePet,1);
    CHECK(other.on_stage[kFoe] == 1 && raw(other,kBurn) == 0 && raw(other,kPoison) == 0,
          "real monitored target replacement clears both original active statuses");
    impact(*sibling,false);
    const Exact alternate(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    live(replay,start);
    parked.matches(replay,"actual timers, live timing nodes, discarded RNG ticket and exact tape survive admission");
    for (const auto [active,attribute] : {std::pair{false,true},std::pair{true,false},std::pair{false,false}}) {
        const Exact prior(direct.context());
        const auto actual = impact(*fork,active,attribute);
        prior.matches(direct.context(),"true copied inputs cannot advance original straight play");
        CHECK(actual == impact(direct,active,attribute),"real matching choices reproduce actual native samples and outcome");
        if (active) CHECK((actual.applied == std::vector{kFrost,kBurn}),"second genuine sample takes the different original two-anomaly route");
        Exact(direct.context()).matches(replay,"actual continued HP, PP, stages, timers, timing buckets, RNG and tape agree");
        parked.matches(root,"independent replay cannot mutate the original sampled timers");
        alternate.matches(other,"independent replay cannot touch the real replacement lane");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
