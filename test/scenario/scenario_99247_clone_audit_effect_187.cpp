// Real 21595 [4,4,187:3,3] heals at ROUND_END only after the foe actually
// executes an Attribute. The opening recovery happens before the clone.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kMove = 21595, kBuff = 20010, kBasic = 10037, kMax = 6500, kHeal = kMax/3;
constexpr State kTiming = State::BATTLE_ROUND_END;
constexpr unsigned kSeed = 1234u;

std::array<SeerRobot,2> fixture() {
    const std::array<int,5> moves{kMove,kBasic,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"conditional regen caster",moves,200,200,kMax);
    const auto reserve = scenario::make_pet(2,"conditional regen reserve",moves,200,200,kMax);
    const auto foe = scenario::make_pet(3,"conditional regen target",{kBasic,kBuff,kBasic,kBasic,kBasic},140,3500,7200);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,empty,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

const ContinuousEffect* window(const BattleContext& ctx) {
    for (const auto& [key,node] : ctx.skills_effects.at(kTiming,kOwner)) {
        if (node.source_id_ == 187) return &node;
    }
    return nullptr;
}

void shape(const BattleContext& ctx,int opened) {
    const auto* node = window(ctx);
    CHECK(node && node->getTriggerState() == kTiming && node->owner() == kOwner && node->scope_ == EffectScope::ON_STAGE &&
              node->valid_id_ == ctx.round_effect_valid_id[kOwner] && node->getRegisteredRound() == opened &&
              node->getDurationRounds() == 3 && !node->isExpired(ctx.roundCount) && !node->once_,"original round-end scope, metadata and live window remain exact");
    const auto& e = *node->getEffect();
    const auto& cast = pet(ctx,kOwner).skills[0].effectBranches().at(SkillExecResult::HIT)[2].effect;
    CHECK((e.id == 187 && e.logic == cast.logic && EffectFactory::is_clone_audited(e) && !e.args.extra &&
           e.args.owned_int_args == std::vector{kOwner,kFoe,3,3} && e.args.owned_vec_offsets == std::vector{0} &&
           e.args.owned_vec_sizes == std::vector{4}),"the real round-end bridge uses its unchanged owned layout and audited function identity");
}

void inspect(const Skills& move) {
    const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
    const std::array ids {4,4,187};
    const std::array args {std::vector{kOwner,kFoe,1,100,1},std::vector{kOwner,kFoe,3,100,1},std::vector{kOwner,kFoe,3,3}};
    CHECK(move.id == kMove && move.type == SkillType::Attribute && move.accuracy == 100 && move.must_hit &&
              move.priority == 0 && move.maxPP == 10 && move.carryEffects.empty() && hit.size() == ids.size(),
          "complete real 21595 retains both stat clauses and original skill flags");
    for (std::size_t i=0; i<ids.size(); ++i) {
        const auto& e = hit[i].effect;
        CHECK(e.id == ids[i] && e.args.owned_int_args == args[i] && EffectFactory::is_clone_audited(e) &&
                  !e.args.extra && !Skills::is_parsed_unit_effect(e),"original native clauses and parameters stay in actual order");
    }
}

void play(auto& game,Action own,int own_slot,int foe_slot,bool restores) {
    const auto& ctx = game.context();
    const auto& old = pet(ctx,kOwner);
    const auto& target = own == Action::ChoosePet ? ctx.seerRobot[kOwner].elfPets[own_slot] : old;
    const int hp = target.hp(), old_hp = old.hp(), round = ctx.roundCount;
    const auto& move = pet(ctx,kFoe).skills[foe_slot];
    const int pp = move.pp, stage = ctx.ability_levels[kFoe][0];
    const auto use = ctx.skill_use_seq[kFoe];
    const auto draws = ctx.rng().draw_count();
    const auto from = ctx.tape_.samples().size();
    const bool attribute = foe_slot == 1;
    if (attribute) check_native(move,4,{0,100,2});
    CHECK(move.id == (attribute ? kBuff : kBasic) && move.must_hit,"actual real opposing skill retains its original hit flags");
    if (restores) CHECK(attribute && kMax-hp >= kHeal,"this actual round has a real Attribute and exactly enough wound to witness the full uncapped heal");
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,Action::SelectSkill,foe_slot);
    fresh_decision(ctx);
    CHECK(ctx.roundCount == round+1 && move.pp == pp-1 && ctx.skill_use_seq[kFoe] == use+1 &&
              ctx.rng().draw_count() == draws+int(!attribute),"actual opposing use, finite PP and appropriate red variance are preserved");
    const int red = attribute ? 0 : ctx.ws.raw_attack_damage[kFoe];
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner],restores ? kHeal : 0,
             "187 cloned round-end node restores the actual one-third after genuine Attribute use");
    CHECK(target.hp() == hp-red+(restores ? kHeal : 0) && target.hp() > 0 &&
              (attribute ? ctx.ability_levels[kFoe][0] == std::min(6,stage+2) : red > 0),
          "the genuinely executed outcome is proved independently of the actual recovery");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_HEAL_RESTORED && e.target == kOwner && e.amount == kHeal;
    }),int(restores),"the exact actual window heal has its own tape entry");
    if (own == Action::ChoosePet) CHECK(ctx.on_stage[kOwner] == own_slot && old.hp() == old_hp,
                                       "true alternative replacement receives red without touching the old roster HP");
    std::cout << "187: round=" << round << " slot=" << ctx.on_stage[kOwner] << " Attribute=" << attribute
              << " red=" << red << " actual heal=" << ctx.ws.last_heal_amount[kOwner] << std::endl;
}

int start(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[0];
    inspect(move);
    play(game,Action::Skip,0,0,false);
    play(game,Action::Skip,0,0,false);
    const int opened = ctx.roundCount, pp = move.pp;
    play(game,Action::SelectSkill,0,1,true);
    CHECK(move.pp == pp-1 && ctx.ability_levels[kOwner][1] == 1 && ctx.ability_levels[kOwner][3] == 1,
          "real carrier paid PP, produced both genuine boosts and already restored actual HP before the fork");
    shape(ctx,opened);
    return opened;
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx,const char* label) const {
        base.matches(ctx,label);
        CHECK(raw == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": actual raw timers and RNG draws differ");
    }
};

void test() {
    Source mother(fixture(),kSeed), direct(fixture(),kSeed);
    const int opened = start(mother), independently = start(direct);
    CHECK_EQ(independently,opened,"straight independent recovery opens the real live window in the same round");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"actual after-recovery decision matches independent play");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    play(*sibling,Action::ChoosePet,1,0,false);
    CHECK(kMax-pet(other,kOwner).hp() >= kHeal,"the new active slot has genuine room to heal if the old effect leaked");
    play(*sibling,Action::Skip,0,1,false);
    const Exact alternate(other);
    auto fork = mother.clone();
    const auto& replay = fork->context();
    shape(replay,opened);
    parked.matches(replay,"actual healing ledger and still-live original checker survive admission together");
    for (const auto [slot,active] : {std::pair{0,false},std::pair{1,true},std::pair{1,false}}) {
        const Exact before(direct.context());
        play(*fork,Action::Skip,0,slot,active);
        before.matches(direct.context(),"real continued attacks or attributes cannot advance independent play");
        play(direct,Action::Skip,0,slot,active);
        Exact(direct.context()).matches(replay,"same genuine choices reproduce HP, PP, stages, timers, timing buckets, RNG and tape");
        parked.matches(root,"continued clone cannot consume original recovery or window");
        alternate.matches(other,"continued clone cannot heal the genuine replacement in another branch");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
