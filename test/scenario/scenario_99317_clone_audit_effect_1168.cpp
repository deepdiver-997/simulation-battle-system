// SQLite moves 25459 [1168:1,532:4,3,843:2,2] and 28596 [1168:1,532:4,2,843:2,2].
// Actual 30965 [756:100,Burn] supplies either gate. No seeded stages, timers, or HP edits.
#include "clone_audit_harness.h"

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kBurn = int(AbnormalStatusId::Burn);
constexpr int kPrimary = 25459, kVariant = 28596, kFire = 30965, kWound = 20343, kBasic = 10037, kFast = 11043;
constexpr int kOwnerMax = 7200, kFoeMax = 10400, kReserveMax = 12000;
constexpr int kFireSlot = 2, kAttackSlot = 3, kSlots = BattleContext::kAbilityLevelSlotCount;
constexpr unsigned kSeed = 1234u;
constexpr State kCast = State::BATTLE_FIRST_SKILL_EFFECT, kPriority = State::BATTLE_FIRST_MOVE_RIGHT;
constexpr State kFirstAfter = State::BATTLE_FIRST_AFTER_ACTION, kSecondAfter = State::BATTLE_SECOND_AFTER_ACTION;
enum class Gate { None, Self, Foe };

std::array<SeerRobot, 2> fixture() {
    const auto caster = scenario::make_pet(1, "1168 caster", {kPrimary,kVariant,kFire,kBasic,kBasic}, 220, 220, kOwnerMax);
    const auto bar = std::array{kWound,kBasic,kFire,kFast,kBasic};
    const auto foe = scenario::make_pet(2, "1168 original opponent", bar, 140, 180, kFoeMax);
    const auto reserve = scenario::make_pet(3, "1168 replacement opponent", bar, 140, 180, kReserveMax);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({caster,empty,empty,empty,empty,empty}), SeerRobot({foe,reserve,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }
int max_hp(const ElfPet& p) { return p.numericalBase[NumericalPropertyIndex::HP]; }
int holder(Gate gate) { return gate == Gate::None ? -1 : gate == Gate::Self ? kOwner : kFoe; }

void turn(auto& game, Action own, int own_slot, Action foe, int foe_slot) {
    const auto& ctx = game.context();
    const int round = ctx.roundCount;
    submit(game,kOwner,own,own_slot);
    submit(game,kFoe,foe,foe_slot);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"exactly one genuine FSM round completed");
}

void check_gate(const BattleContext& ctx, Gate gate) {
    for (int side : {kOwner,kFoe}) for (int id = 0; id <= kOfficialAbnormalStatusMaxId; ++id) {
        CHECK_EQ(ctx.has_active_abnormal_status(side,id),side == holder(gate) && id == kBurn,
                 "only the expected side has a real unexpired anomaly, Burn");
    }
}

void levels(const BattleContext& ctx, int expected) {
    for (int stat = 0; stat < kSlots; ++stat) {
        CHECK_EQ(ctx.ability_levels[kOwner][stat],expected,"caster authoritative stage " << stat);
        CHECK_EQ(ctx.ws.view_levels[kOwner][stat],expected,"caster calculation view stage " << stat);
        CHECK(ctx.ability_levels[kFoe][stat] == 0 && ctx.ws.view_levels[kFoe][stat] == 0,"1168 does not promote the opponent");
    }
}

int burn_debits(const BattleContext& ctx, std::size_t from, int side) {
    const int amount = max_hp(pet(ctx,side))/8;
    return count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.actor == side && e.target == side &&
               e.damage_kind == int(DamageKind::TRUE_DMG) && e.amount == amount &&
               (e.state == int(State::BATTLE_FIRST_ACTION_START) || e.state == int(State::BATTLE_SECOND_ACTION_START));
    });
}

void prepare(Source& game, Gate gate) {
    const auto& ctx = game.context();
    const auto& wound = pet(ctx,kFoe).skills[0];
    check_native(wound,28,{5});
    CHECK(wound.id == kWound && wound.accuracy == 100 && !wound.must_hit && wound.maxPP == 20,"unaltered finite HP setup skill");
    for (int i = 0; i < 3; ++i) {
        SbsRng witness(ctx.rng());
        witness.next();
        const int hp = pet(ctx,kOwner).hp(), pp = wound.pp;
        turn(game,Action::Skip,0,Action::SelectSkill,0);
        CHECK(hp-pet(ctx,kOwner).hp() == kOwnerMax/5 && pp-wound.pp == 1 &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"real native percent attack opens a healing deficit");
    }
    check_gate(ctx,Gate::None);
    const auto from = ctx.tape_.samples().size();
    if (gate == Gate::None) {
        turn(game,Action::Skip,0,Action::Skip,0);
    } else {
        const int target = holder(gate), attacker = 1-target;
        const auto& fire = pet(ctx,attacker).skills[kFireSlot];
        check_native(fire,756,{100,kBurn});
        CHECK(fire.id == kFire && fire.type == SkillType::Physical && fire.accuracy == 95 && !fire.must_hit &&
              fire.maxPP == 5 && fire.priority == 0 && fire.power == 140 && !fire.critical_strike_rate,"real 30965 is unchanged");
        const int hp = pet(ctx,target).hp(), pp = fire.pp, round = ctx.roundCount;
        SbsRng witness(ctx.rng());
        const int ticket = witness.next()%100;
        CHECK(ticket == 17 && ticket < fire.accuracy,"30965 naturally hits with the genuine accuracy draw");
        witness.next(); // Real damage variance; the native 100% anomaly needs no further draw.
        turn(game,attacker == kOwner ? Action::SelectSkill : Action::Skip,kFireSlot,
                  attacker == kFoe ? Action::SelectSkill : Action::Skip,kFireSlot);
        const int red = ctx.ws.raw_attack_damage[attacker];
        const int ticks = burn_debits(ctx,from,target);
        CHECK(red > 0 && pp-fire.pp == 1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
              ctx.get_abnormal_status_end_round(target,kBurn) == round+2 && ticks == int(attacker == kOwner) &&
              hp-pet(ctx,target).hp() == red+ticks*max_hp(pet(ctx,target))/8,
              "genuine Burn arrives on native red; its first separate debit depends on actual turn order");
        CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
            return e.type == EventType::EVENT_ANOMALY_APPLIED && e.actor == attacker && e.target == target && e.amount == kBurn;
        }),1,"native 756 emits one real Burn event");
        std::cout << "1168 Burn: side=" << target << " naturalAccuracy=" << ticket << " red=" << red
                  << " applicationRoundTick=" << ticks*max_hp(pet(ctx,target))/8 << '\n';
    }
    check_gate(ctx,gate);
    levels(ctx,0);
}

void check_carrier(const Skills& move, int slot) {
    const auto& all = move.effectBranches();
    const auto at = all.find(SkillExecResult::HIT);
    CHECK(move.id == (slot == 0 ? kPrimary : kVariant) && move.type == SkillType::Attribute && move.must_hit &&
          move.accuracy == (slot == 0 ? 100 : 95) && move.maxPP == 5 && move.priority == 0 && move.power == 0 &&
          !move.critical_strike_rate && move.carryEffects.empty() && all.size() == 1 && at != all.end() && at->second.size() == 3,
          "the entire authentic Attribute carrier retains its original three HIT clauses and unmodified skill fields");
    const auto& sel = move.selection_effects();
    CHECK(sel.size() == 1 && sel[0].registerState == kPriority && Skills::is_base_priority_effect(sel[0].effect),
          "the carrier only has the ordinary base priority at selection");
    const int ids[] = {1168,532,843};
    const std::vector<int> args[] = {{kOwner,kFoe,1},{kOwner,kFoe,4,slot == 0 ? 3 : 2},{kOwner,kFoe,2,2}};
    for (int i = 0; i < 3; ++i) {
        const auto& node = at->second[i];
        const auto& e = node.effect;
        CHECK(node.registerState == kCast && e.left_round == 0 && e.id == ids[i] && e.args.owned_int_args == args[i] &&
              !e.args.extra && !Skills::is_parsed_unit_effect(e) && EffectFactory::is_clone_audited(e) &&
              e.logic && e.logic == EffectFactory::getInstance().getEffect(ids[i]).logic,
              "keep original ordered registered native clause and owned payload " << ids[i]);
    }
}

void check_windows(const BattleContext& ctx, int cast_round, int denom) {
    const auto display = nlohmann::json::parse(ctx.getFullStateJson()).at("skillEffects");
    for (const auto timing : {kFirstAfter,kSecondAfter,kPriority}) {
        const bool pr = timing == kPriority;
        const int id = pr ? 843 : 532, start = cast_round+int(pr), duration = pr ? 2 : 4;
        const std::vector args{kOwner,kFoe,pr ? 2 : denom};
        int n = 0;
        for (const auto& [key,node] : ctx.skills_effects.at(timing,kOwner)) {
            if (node.source_id_ != id || node.isExpired(ctx.roundCount) || node.valid_id_ != ctx.round_effect_valid_id[kOwner]) continue;
            const auto& e = *node.getEffect();
            CHECK(e.id == id && e.logic == EffectFactory::getInstance().getEffect(id).logic && EffectFactory::is_clone_audited(e) &&
                  node.owner() == kOwner && node.getTriggerState() == timing && node.scope_ == EffectScope::ON_STAGE &&
                  !node.once_ && !node.isActionOneShot() && node.isRoundEffect() && node.getRegisteredRound() == start &&
                  node.getDurationRounds() == duration && !e.args.extra && e.args.owned_int_args == args &&
                  e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{3},
                  "native " << id << " retains timing, scope, extent, identity and exact copied owned payload");
            ++n;
        }
        CHECK_EQ(n,1,"exactly one native node per expected timing");
        const auto& entries = display.at(std::to_string(int(timing))+"_p0").at("effects");
        CHECK(std::ranges::any_of(entries,[&](const auto& x) {
            return x.at("sourceId") == id && x.at("registeredRound") == start && x.at("duration") == duration &&
                   x.at("args") == args && x.at("invalidated") == false && x.at("isExpired") == false;
        }),"live native co-carrier " << id << " is also present in fullstate");
    }
}

void check_heal(const BattleContext& ctx, std::size_t from, int heal, State timing) {
    CHECK_EQ(ctx.ws.last_heal_amount[kOwner],heal,"532 records only actual restored HP");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        if (e.type != EventType::EVENT_HEAL_RESTORED) return false;
        CHECK(e.target == kOwner && e.amount == heal && e.state == int(timing),"native 532 heal at actual AFTER_ACTION");
        return true;
    }),int(heal > 0),"one heal event when eligible and wounded");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        if (e.type != EventType::EVENT_TAKE_DAMAGE || e.damage_kind != int(DamageKind::PERCENT_VALUE)) return false;
        CHECK(e.actor == kOwner && e.target == kFoe && e.amount == heal && e.state == int(timing),"equal native 532 pink is a distinct co-carrier debit");
        return true;
    }),int(heal > 0),"exactly one matching 532 pink event or none");
}

void boost(auto& game, Gate gate, int slot=0, int before=0, bool swap=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& old_target = pet(ctx,kFoe);
    const auto& target = swap ? ctx.seerRobot[kFoe].elfPets[1] : old_target;
    check_gate(ctx,gate);
    check_carrier(move,slot);
    levels(ctx,before);
    const int hp = pet(ctx,kOwner).hp(), tp = target.hp(), old_hp = old_target.hp(), round = ctx.roundCount, pp = move.pp;
    const auto from = ctx.tape_.samples().size();
    const auto rng = cursor(ctx);
    const int self_tick = gate == Gate::Self ? kOwnerMax/8 : 0;
    const int foe_tick = gate == Gate::Foe ? max_hp(target)/8 : 0;
    const int denom = slot == 0 ? 3 : 2, heal = std::min(kOwnerMax/denom,kOwnerMax-hp+self_tick);
    const int rises = gate == Gate::None ? 1 : 2;
    turn(game,Action::SelectSkill,slot,swap ? Action::ChoosePet : Action::Skip,int(swap));
    if (swap) CHECK(ctx.on_stage[kFoe] == 1 && old_target.hp() == old_hp &&
                   count_events(ctx,from,[](const auto& e) {return e.type == EventType::EVENT_SWAP && e.actor == kFoe;}) == 1,
                   "real opponent switch leaves the original target untouched");
    CHECK(move.pp == pp-1 && cursor(ctx) == rng && !ctx.is_second_mover(kOwner) && ctx.ws.raw_attack_damage[kOwner] == 0,
          "actual sure-hit Attribute consumes one finite PP without a roll or red damage");
    CHECK_EQ(count_events(ctx,from,[&](const auto& e) {
        return e.type == EventType::EVENT_SKILL_USED && e.actor == kOwner && e.skill_id == move.id && e.used_attribute;
    }),1,"one original 1168 carrier really executed");
    std::array<int,kSlots> steps{};
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) for (const auto& e : ctx.tape_.samples()[i].events) {
        if (e.type != EventType::EVENT_STAT_CHANGED) continue;
        CHECK(e.target == kOwner && e.stat_index >= 0 && e.stat_index < kSlots && e.state == int(kCast),"only the caster's six stages change at the skill-effect timing");
        CHECK(e.level_delta == 1 && e.level_after == before+(++steps[e.stat_index]),"first +1, followed by exactly the same +1 only on a real gate");
    }
    for (int n : steps) CHECK_EQ(n,rises,"number of native +1 events per stage, including Accuracy");
    levels(ctx,before+rises);
    check_windows(ctx,round,denom);
    CHECK(burn_debits(ctx,from,kOwner) == int(self_tick > 0) && burn_debits(ctx,from,kFoe) == int(foe_tick > 0),
          "only the real afflicted side pays its independent action-start periodic debit");
    CHECK(heal > 0 && pet(ctx,kOwner).hp() == hp+heal-self_tick && target.hp() == tp-heal-foe_tick,
          "separate HP accounts for equal 532 heal/pink and authentic Burn");
    check_heal(ctx,from,heal,kFirstAfter);
    check_gate(ctx,Gate::None); // The original two-round Burn has naturally expired, not been dispelled by 1168.
    std::cout << "1168 cast: move=" << move.id << " gateSide=" << holder(gate) << " stages=" << before+rises
              << " heal=pink=" << heal << " selfBurn=" << self_tick << " foeBurn=" << foe_tick
              << " targetSlot=" << ctx.on_stage[kFoe] << '\n';
}

struct Hit { int red, received, heal, priority; bool operator==(const Hit&) const = default; };

Hit strike(auto& game, bool priority, bool healing, int denom, const char* label) {
    const auto& ctx = game.context();
    const auto& own = pet(ctx,kOwner).skills[kAttackSlot];
    const auto& opp = pet(ctx,kFoe).skills[kAttackSlot];
    CHECK(own.id == kBasic && opp.id == kFast && own.priority == 0 && opp.priority == 1 && own.must_hit && opp.must_hit &&
          own.maxPP == 20 && opp.maxPP == 20 && own.effectBranches().empty() && opp.effectBranches().empty(),"unaltered finite red-only follow-ups genuinely compete against +1 priority");
    const int hp = pet(ctx,kOwner).hp(), tp = pet(ctx,kFoe).hp(), pp = own.pp, foe_pp = opp.pp;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    witness.next();
    witness.next();
    turn(game,Action::SelectSkill,kAttackSlot,Action::SelectSkill,kAttackSlot);
    const int red = ctx.ws.raw_attack_damage[kOwner], received = ctx.ws.raw_attack_damage[kFoe];
    const int heal = healing ? std::min(kOwnerMax/denom,kOwnerMax-hp+(priority ? 0 : received)) : 0;
    CHECK(own.pp == pp-1 && opp.pp == foe_pp-1 && cursor(ctx) == std::pair(witness.state(),witness.draw_count()) &&
          red > 0 && received > 0 && pet(ctx,kOwner).hp() == hp+heal-received && pet(ctx,kFoe).hp() == tp-red-heal,
          "true follow-up attacks spend finite PP and exactly account for red damage, pink and healing on the two RNG draws");
    std::vector<int> order;
    for (std::size_t i = from; i < ctx.tape_.samples().size(); ++i) for (const auto& e : ctx.tape_.samples()[i].events)
        if (e.type == EventType::EVENT_SKILL_USED) order.push_back(e.actor);
    CHECK((order == (priority ? std::vector{kOwner,kFoe} : std::vector{kFoe,kOwner}) &&
           ctx.ws.preemptive_level[kOwner] == (priority ? 2 : 0) && ctx.ws.preemptive_level[kFoe] == 1 &&
           ctx.is_second_mover(kOwner) != priority),"native 843 flips real move order for exactly two following rounds");
    check_heal(ctx,from,heal,priority ? kFirstAfter : kSecondAfter);
    std::cout << "1168 follow: branch=" << label << " round=" << ctx.roundCount << " red=" << red << " incoming=" << received
              << " heal=pink=" << heal << " priority=" << ctx.ws.preemptive_level[kOwner] << std::endl;
    return {red,received,heal,ctx.ws.preemptive_level[kOwner]};
}

struct Exact {
    Checkpoint base;
    decltype(BattleContext::abnormal_status_end_round) timers;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    explicit Exact(const BattleContext& ctx) : base(ctx),timers(ctx.abnormal_status_end_round),rng(cursor(ctx)) {}
    void matches(const BattleContext& ctx, const char* label) const {
        base.matches(ctx,label);
        CHECK(timers == ctx.abnormal_status_end_round && rng == cursor(ctx),label << ": raw true anomaly timers and RNG cursor/count agree");
    }
};

void test() {
    Source neutral(fixture(),kSeed), foe_burn(fixture(),kSeed);
    prepare(neutral,Gate::None);
    boost(neutral,Gate::None);
    prepare(foe_burn,Gate::Foe);
    auto active_gate = foe_burn.clone();
    const Exact active(foe_burn.context());
    active.matches(active_gate->context(),"live opponent Burn is copied before evaluating 1168");
    boost(*active_gate,Gate::Foe);
    active.matches(foe_burn.context(),"the cloned trigger and original Burn tick leave the source untouched");
    boost(foe_burn,Gate::Foe);
    Exact(foe_burn.context()).matches(active_gate->context(),"the true opponent-Burn gate branches match exactly");

    Source mother(fixture(),kSeed), direct(fixture(),kSeed), alt_direct(fixture(),kSeed);
    for (auto* g : {&mother,&direct,&alt_direct}) {
        prepare(*g,Gate::Self);
        boost(*g,Gate::Self);
    }
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"separate same-seed native play reaches the exact self-Burn doubled cast decision");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    levels(replay,2);
    check_windows(replay,root.roundCount-1,3);
    parked.matches(replay,"actual copied six doubled stages, 532/843, HP, PP, RNG and tape at decision");

    auto sibling = mother.clone();
    const auto& alternate = sibling->context();
    boost(*sibling,Gate::None,1,2,true);
    boost(alt_direct,Gate::None,1,2,true);
    CHECK(strike(*sibling,true,true,2,"switched fork") == strike(alt_direct,true,true,2,"switched direct"),
          "real alternate selection and switched target have the same independent continuation");
    const Exact other(alternate);
    other.matches(alt_direct.context(),"the alternate 28596/true switch branch is exactly replayable");
    parked.matches(root,"true switch and alternate skill never modify the source");
    parked.matches(replay,"true switch and alternate skill never modify the normal fork at the checkpoint");

    // Precise MUT insertion point: after clone admission / exact checks, before the first actual attack.
    for (int i = 0; i < 4; ++i) {
        const Exact before(direct.context());
        const auto actual = strike(*fork,i < 2,i < 3,3,"fork");
        before.matches(direct.context(),"a real clone round cannot advance independent direct play");
        const auto expected = strike(direct,i < 2,i < 3,3,"direct");
        CHECK_EQ(actual.red,expected.red,"1168 copied doubled physical Attack stage drives the same real post-clone red hit");
        CHECK(actual == expected,"real priority, counters and equal heal/pink also match the independent round");
        Exact(direct.context()).matches(replay,"exact independent HP, stages, PP, timers, buckets, RNG and full tape");
        parked.matches(root,"the original stays parked on its genuine +2 and original target");
        other.matches(alternate,"the real variant/switch sibling stays separate while the replay continues");
    }
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    test();
}
