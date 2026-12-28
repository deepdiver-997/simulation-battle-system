// Whole original 14843 and 15426 take different affected slots. Their
// after-action bridge boosts only on a genuine surviving target.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kPhysical = 14843, kSpecial = 15426, kBasic = 10037, kFast = 11043;
constexpr int kAtk = 0, kBitmapSlot2 = 2, kSpeed = 4;
constexpr State kFirst = State::BATTLE_FIRST_AFTER_ACTION, kSecond = State::BATTLE_SECOND_AFTER_ACTION;

std::array<SeerRobot,2> fixture(bool lethal=false) {
    const auto moves = std::array{kPhysical,kSpecial,kBasic,kBasic,kBasic};
    const auto owner = scenario::make_pet(1,"after-hit caster",moves,200,220,6600);
    const auto reserve = scenario::make_pet(2,"after-hit reserve",moves,200,220,6600);
    const auto foe_moves = std::array{kFast,kBasic,kBasic,kBasic,kBasic};
    const auto foe = scenario::make_pet(3,"after-hit target",foe_moves,140,180,lethal ? 50 : 7000);
    const auto target_reserve = scenario::make_pet(4,"after-hit target reserve",foe_moves,140,180,7300);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),SeerRobot({foe,target_reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

void check_bridges(const BattleContext& ctx,const Effect& cast,int opened,int slot) {
    int count = 0;
    for (const auto timing : {kFirst,kSecond}) {
        for (const auto& [key,node] : ctx.skills_effects.at(timing,kOwner)) {
            if (node.source_id_ != 523) continue;
            ++count;
            const auto& e = *node.getEffect();
            CHECK(node.owner() == kOwner && node.getTriggerState() == timing && node.scope_ == EffectScope::ON_STAGE &&
                      node.valid_id_ == ctx.round_effect_valid_id[kOwner] && node.getRegisteredRound() == opened &&
                      node.getDurationRounds() == 1 && !node.once_,"original physical bridge in the timing bucket keeps its exact one-round lifetime");
            CHECK((e.id == 523 && e.logic == cast.logic && e.args.owned_int_args == std::vector{kOwner,kFoe,1-slot,0,slot,0,1,0} &&
                   e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{8} &&
                   EffectFactory::is_clone_audited(e) && !e.args.extra),"original bitmap is owned and carries the native function identity");
        }
    }
    CHECK(count > 0,"actual original bridge remains physically represented at this decision");
}

int cast(auto& game,int slot,bool foe_first=false,bool lethal=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& effect = slot == 0 ? check_native(move,523,{1,0,0,0,1,0}) : check_native(move,523,{0,0,1,0,1,0});
    CHECK(move.id == (slot == 0 ? kPhysical : kSpecial) && move.type == (slot == 0 ? SkillType::Physical : SkillType::Special) &&
              move.power == 150 && move.accuracy == 95 && !move.must_hit && move.priority == 0 && move.maxPP == 5 && move.carryEffects.empty(),
          "original full attack carriers preserve distinct bitmap, normal hit and finite PP");
    const auto& opposing = pet(ctx,kFoe).skills[0];
    const int round = ctx.roundCount, hp = pet(ctx,kFoe).hp(), pp = move.pp, opp_pp = opposing.pp;
    const int stat = slot == 0 ? kAtk : kBitmapSlot2;
    const int before = ctx.ability_levels[kOwner][stat], speed = ctx.ability_levels[kOwner][kSpeed];
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    if (foe_first) {
        CHECK(opposing.id == kFast && opposing.must_hit && opposing.priority == 1,"real original +1 move beats the user's speed");
        witness.next();
    }
    const int roll = witness.next()%100;
    const bool hits = roll < move.accuracy;
    if (hits) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,foe_first ? Action::SelectSkill : Action::Skip,0);
    if (lethal) {
        CHECK(ctx.currentState == State::CHOOSE_AFTER_DEATH && ctx.need_input() && ctx.current_player_id_ == kFoe &&
                  ctx.is_death_registered(kFoe,ctx.on_stage[kFoe]) && pet(ctx,kFoe).hp() == 0,
              "the original attack genuinely defeated its target and asks for a lawful replacement");
    } else {
        fresh_decision(ctx);
        CHECK_EQ(ctx.roundCount,round+1,"actual surviving target reaches the next decision");
    }
    const int raw = ctx.ws.raw_attack_damage[kOwner];
    const bool boosted = hits && !lethal;
    CHECK_EQ(move.pp,pp-1,"real selected carrier pays its original finite PP");
    CHECK_EQ(opposing.pp,opp_pp-int(foe_first),"genuinely selected opposing priority move pays finite PP");
    CHECK_EQ(hp-pet(ctx,kFoe).hp(),std::min(raw,hp),"real damage matches measured pre-debit HP and raw red");
    CHECK((raw > 0) == hits && cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"actual accuracy and attack variance preserve the untouched RNG stream");
    CHECK_EQ(ctx.ability_levels[kOwner][stat],before+int(boosted),"real selected bitmap changes exactly the originally supplied raw ability slot");
    CHECK_EQ(ctx.ability_levels[kOwner][kSpeed],speed+int(boosted),"real selected bitmap changes original Speed");
    int red_pos = -1, boost_pos = -1;
    std::vector<int> changed;
    for (std::size_t i=from; i<ctx.tape_.samples().size(); ++i) {
        const auto& sample = ctx.tape_.samples()[i];
        for (const auto& e : sample.events) {
            if (e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == kOwner && e.target == kFoe && e.damage_kind == int(DamageKind::NORMAL)) red_pos = int(i);
            if (e.type == EventType::EVENT_STAT_CHANGED && e.target == kOwner) {
                CHECK(e.level_delta == 1 && sample.state == int(foe_first ? kSecond : kFirst),"actual changed slots use corresponding original after-action bucket");
                boost_pos = int(i);
                changed.push_back(e.stat_index);
            }
        }
    }
    const std::vector<int> expected = boosted ? std::vector{stat,kSpeed} : std::vector<int>{};
    CHECK(changed == expected && (red_pos >= 0) == hits && (!boosted || red_pos < boost_pos),"original post-red feedback stages have distinct exact tape events; a genuine defeat or miss has none");
    if (boosted) check_bridges(ctx,effect,round,slot);
    std::cout << "523: move=" << move.id << " roll=" << roll << " raw=" << raw << " boost=" << boosted << " second=" << foe_first << std::endl;
    return raw;
}

int basic(auto& game,bool switch_first=false) {
    const auto& ctx = game.context();
    if (switch_first) {
        submit(game,kOwner,Action::ChoosePet,1);
        submit(game,kFoe,Action::Skip);
        fresh_decision(ctx);
        CHECK(ctx.on_stage[kOwner] == 1 && ctx.ability_levels[kOwner][kAtk] == 0 && ctx.ability_levels[kOwner][kSpeed] == 0,
              "true caster replacement cannot inherit the previous post-action stages or original native attack");
    }
    const auto& move = pet(ctx,kOwner).skills[2];
    const int hp = pet(ctx,kFoe).hp(), pp = move.pp, attack = ctx.ability_levels[kOwner][kAtk];
    const auto draws = ctx.rng().draw_count();
    submit(game,kOwner,Action::SelectSkill,2);
    submit(game,kFoe,Action::Skip);
    fresh_decision(ctx);
    const int red = hp-pet(ctx,kFoe).hp();
    CHECK(red > 0 && red == ctx.ws.raw_attack_damage[kOwner] && move.pp == pp-1 && ctx.rng().draw_count() == draws+1 &&
              ctx.ability_levels[kOwner][kAtk] == attack,"true ordinary red reflects retained stages without retriggering original expired bridge");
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
    Source mother(fixture(),1234u), direct(fixture(),1234u), second(fixture(),1234u),
        killed(fixture(true),1234u), missed(fixture(),14u);
    const int raw = cast(mother,0), independent = cast(direct,0);
    const int later = cast(second,1,true), fatal = cast(killed,0,false,true), failed = cast(missed,0);
    CHECK(raw == independent && raw == fatal && later > 0 && failed == 0,"actual raw, timing, lethal and naturally missed cases are distinct");
    const auto& second_root = second.context();
    const Exact second_parked(second_root);
    auto second_fork = second.clone();
    const auto& second_copy = second_fork->context();
    CHECK(second_copy.ability_levels[kOwner][kBitmapSlot2] == 1 && second_copy.ability_levels[kOwner][kAtk] == 0 &&
              second_copy.ability_levels[kOwner][kSpeed] == 1,"true second-mover copy preserves the different raw bitmap slots 2 and 4");
    second_parked.matches(second_copy,"true second-mover actual bitmap survived admission");
    const int later_red = basic(*second_fork);
    second_parked.matches(second_root,"the admitted second-mover copy does not advance its source");
    const int later_control = basic(second);
    CHECK_EQ(later_red,later_control,"continued true second-mover cases retain the same ordinary damage");
    Exact(second_root).matches(second_copy,"actual original second-mover stages and actual continuation agree");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"independent original actual stage changes reach the same legal decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(replay.ability_levels[kOwner][kAtk],1,"523 clone retains the actual post-attack Attack stage");
    CHECK(replay.ability_levels[kOwner][kSpeed] == 1 && replay.ability_levels[kOwner][kBitmapSlot2] == 0,
          "copied actual physical bitmap includes Speed but not the other carrier's raw slot 2");
    parked.matches(replay,"actual physical stages, bridge buckets, normal red and RNG survive admission");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const int unboosted = basic(*sibling,true);
    const Exact alternate(other);
    for (int i : {0,1}) {
        const Exact before(direct.context());
        const int red = basic(*fork);
        if (i == 0) CHECK(red > unboosted && cursor(replay) == cursor(other),"actual original stage increases later ordinary red on the same variance versus real reserve");
        before.matches(direct.context(),"copied attack does not advance independent real decision");
        const int reference = basic(direct);
        CHECK_EQ(red,reference,"actual original next attack red is reproduced exactly");
        Exact(direct.context()).matches(replay,"matched real HP, finite PP, stage, raw timers, buckets, RNG and tape agree");
        parked.matches(root,"real subsequent damage cannot advance original decision");
        alternate.matches(other,"the true reserve continuation remains independent");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
