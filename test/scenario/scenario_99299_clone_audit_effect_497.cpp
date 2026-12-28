// Full popular 17912 transfers a real Attack stage and advances its native
// on-stage fixed counter. Actual elemental predator doubles after the cap.
#include "clone_audit_harness.h"
#include <numerical-calculation/calculation.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 497, kFull = 17912, kSmaller = 15256, kBasic = 10037, kBoost = 20010;
constexpr int kGrass = 1, kWater = 2, kFire = 3;

std::array<SeerRobot,2> fixture() {
    const auto party = std::array{kFull,kSmaller,kBasic,kBasic,kBasic};
    auto own = scenario::make_pet(1,"actual on-stage counter holder",party,220,220,7000);
    auto reserve = scenario::make_pet(1,"true fresh counter replacement",party,220,220,7000);
    const auto moves = std::array{kBoost,kBasic,kBasic,kBasic,kBasic};
    auto foe = scenario::make_pet(7,"genuine fire predator",moves,150,180,16000);
    auto water = scenario::make_pet(4,"genuine water replacement",moves,150,180,16000);
    own.elementalAttributes = {kGrass,0};
    reserve.elementalAttributes = {kGrass,0};
    foe.elementalAttributes = {kFire,0};
    water.elementalAttributes = {kWater,0};
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({own,reserve,empty,empty,empty,empty}),SeerRobot({foe,water,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx,int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
auto cursor(const BattleContext& ctx) { return std::pair{ctx.rng().state(),ctx.rng().draw_count()}; }

int uses(const ElfPet& caster) {
    const auto& store = caster.on_stage_storage;
    const auto it = store.find(kEffect);
    if (it == store.end()) return 0;
    const auto* n = storage_cast<int>(&it->second);
    CHECK(n && *n > 0,"actual own-on-stage count is a positive exact typed int");
    return *n;
}

void boost(Source& game) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kFoe).skills[0];
    check_native(move,4,{0,100,2});
    const auto rng = cursor(ctx);
    const int pp = move.pp;
    submit(game,kOwner,Action::Skip);
    submit(game,kFoe,Action::SelectSkill);
    fresh_decision(ctx);
    CHECK(move.id == kBoost && move.must_hit && pp-move.pp == 1 && ctx.ability_levels[kFoe][0] == 2 && cursor(ctx) == rng,
          "real preceding boost gives whole popular carrier a truly transferable Attack stage");
}

struct Hit { int ticket,red,fixed,uses; bool operator==(const Hit&) const = default; };

Hit cast(auto& game,int slot,int use_count,bool swapped=false,bool miss=false) {
    const auto& ctx = game.context();
    const auto& move = pet(ctx,kOwner).skills[slot];
    const auto& old = pet(ctx,kFoe);
    const auto& target = swapped ? ctx.seerRobot[kFoe].elfPets[1] : old;
    if (slot == 0) {
        const auto& hit = move.effectBranches().at(SkillExecResult::HIT);
        CHECK(hit.size() == 2 && hit[0].effect.id == 85 && hit[1].effect.id == kEffect &&
                  EffectFactory::is_clone_audited(hit[0].effect) && EffectFactory::is_clone_audited(hit[1].effect) &&
                  hit[0].effect.args.owned_int_args == std::vector({kOwner,kFoe}) &&
                  hit[1].effect.args.owned_int_args == std::vector({kOwner,kFoe,100,100,400}),
              "entire genuine popular carrier preserves both original effects in native order");
    } else check_native(move,kEffect,{25,25,100});
    CHECK(move.id == (slot == 0 ? kFull : kSmaller) && move.type == (slot == 0 ? SkillType::Special : SkillType::Physical) &&
              move.power == (slot == 0 ? 80 : 110) && move.accuracy == (slot == 0 ? 100 : 95) &&
              move.priority == (slot == 0 ? 3 : 0) && !move.must_hit && move.maxPP == (slot == 0 ? 10 : 15) && move.carryEffects.empty(),
          "both authentic original carriers keep real power, accuracy, priority and finite PP");
    const bool predator = target.elementalAttributes[0] == kFire;
    CHECK(pet(ctx,kOwner).elementalAttributes[0] == kGrass &&
              (Calculation::calculateRestraintMultiples(target.elementalAttributes.data(),pet(ctx,kOwner).elementalAttributes.data()) > 1.0) == predator,
          "genuine innate matchup, not the individual skill element, determines the original predator condition");
    const int hp = target.hp(), old_hp = old.hp(), pp = move.pp, round = ctx.roundCount;
    const bool transfers = !miss && !swapped && slot == 0 && ctx.ability_levels[kFoe][0] > 0;
    const auto from = ctx.tape_.samples().size();
    SbsRng witness(ctx.rng());
    const int ticket = witness.next()%100;
    CHECK((ticket >= move.accuracy) == miss,"real skill succeeds or misses on its original natural ticket");
    if (!miss) witness.next();
    submit(game,kOwner,Action::SelectSkill,slot);
    submit(game,kFoe,swapped ? Action::ChoosePet : Action::Skip,int(swapped));
    fresh_decision(ctx);
    const int red = ctx.ws.raw_attack_damage[kOwner], fixed = hp-target.hp()-red;
    const int count = uses(pet(ctx,kOwner));
    const int expected = miss ? 0 : std::min((slot == 0 ? 100 : 25)*use_count,slot == 0 ? 400 : 100)*(predator ? 2 : 1);
    CHECK_EQ(fixed,expected,"497 copied actual use counter pays capped predator-aware fixed HP debit");
    CHECK(ctx.roundCount == round+1 && pp-move.pp == 1 && count == use_count && (red > 0) == !miss &&
              cursor(ctx) == std::pair(witness.state(),witness.draw_count()),"real finite PP and natural hit or miss control the actual native per-entry int counter");
    CHECK_EQ(count_events(ctx,from,[=](const auto& e) {
        return e.type == EventType::EVENT_TAKE_DAMAGE && e.target == kFoe && e.damage_kind == int(DamageKind::FIXED) && e.amount == expected;
    }),int(expected > 0),"original fixed debit is separate from real red");
    CHECK_EQ(count_events(ctx,from,[](const auto& e) {
        return e.type == EventType::EVENT_STAT_BOOSTS_LOST && e.target == kFoe && e.stat_loss_kind == 1;
    }),int(transfers),"the original full carrier really transfers an existing positive stage when possible");
    if (swapped) CHECK(ctx.on_stage[kFoe] == 1 && old.hp() == old_hp,"actual healthy water replacement is reached without reducing the old predator's HP");
    std::cout << "497: round=" << round << " count=" << count << " red=" << red << " fixed=" << fixed << std::endl;
    return {ticket,red,fixed,count};
}

struct Exact {
    nlohmann::json state;
    StateTape tape;
    decltype(BattleContext::abnormal_status_end_round) raw;
    decltype(cursor(std::declval<const BattleContext&>())) rng;
    std::array<int,6> counters{};
    explicit Exact(const BattleContext& ctx) : state(nlohmann::json::parse(ctx.getFullStateJson())),tape(ctx.tape_),
                                                   raw(ctx.abnormal_status_end_round),rng(cursor(ctx)) {
        CHECK(ctx.plugin_storage.empty() && !ctx.tape_.overflowed(),"original counter uses no battle storage and tape is complete");
        for (int side=0; side<2; ++side) for (int slot=0; slot<6; ++slot) {
            const auto& member = ctx.seerRobot[side].elfPets[slot];
            if (side == kOwner) counters[slot] = uses(member);
            CHECK(member.soulmark_storage.empty() && member.on_stage_storage.size() == (side == kOwner && counters[slot] ? 1u : 0u),
                  "compare exact typed on-stage slot for each real creature and no unrelated opaque or battle storage");
        }
        for (const auto* bucket : {&ctx.skills_effects,&ctx.soul_mark_effects,&ctx.suit_effects,&ctx.passive_effects,&ctx.updater_effects}) {
            auto entries = nlohmann::json::array();
            for (const auto& [timing,sides] : bucket->all()) for (int side=0; side<2; ++side) {
                for (const auto& [key,node] : sides[side]) {
                    const auto& e = *node.getEffect();
                    entries.push_back({int(timing),side,key,e.id,node.owner(),node.source_id_,node.valid_id_,node.once_,int(node.scope_),
                                       node.getRegisteredRound(),node.getDurationRounds(),e.args.owned_int_args,
                                       e.args.owned_vec_offsets,e.args.owned_vec_sizes});
                }
            }
            std::sort(entries.begin(),entries.end());
            state["testBuckets"].push_back({bucket->active_round_count(0),bucket->active_round_count(1),std::move(entries)});
        }
        state.erase("uuid");
    }
    void matches(const BattleContext& ctx,const char* label) const {
        const Exact actual(ctx);
        CHECK(actual.state == state && actual.raw == raw && actual.rng == rng && actual.counters == counters,
              label << ": actual fullstate, raw timers, original party typed counters or RNG differ");
        CHECK(actual.tape.samples() == tape.samples() && actual.tape.next_seq() == tape.next_seq(),label << ": full native tape differs");
    }
};

void test() {
    Source mother(fixture(),1234u), direct(fixture(),1234u), missed(fixture(),14u);
    boost(mother);
    boost(direct);
    const auto first = cast(mother,0,1), ref = cast(direct,0,1);
    CHECK(first == ref && first.fixed == 200 && mother.context().ability_levels[kOwner][0] == 2 &&
              mother.context().ability_levels[kFoe][0] == 0,"complete genuine popular first attack pays predator fixed and truly transfers positive Attack");
    CHECK(cast(missed,1,0,false,true).fixed == 0 && uses(pet(missed.context(),kOwner)) == 0,
          "natural miss on real second carrier never creates the typed counter");
    const auto& root = mother.context();
    const Exact parked(root);
    parked.matches(direct.context(),"same genuine hit repeats original typed counter and actual donated Attack");
    auto fork = mother.clone();
    const auto& replay = fork->context();
    CHECK_EQ(uses(pet(replay,kOwner)),1,"true cloned caster retains its genuine first use as a tagged int");
    parked.matches(replay,"actual numerator, prior HP, raw stages and typed owner count preserved by clone");
    auto sibling = mother.clone();
    const auto& other = sibling->context();
    const auto water = cast(*sibling,1,2,true);
    submit(*sibling,kOwner,Action::ChoosePet,1);
    submit(*sibling,kFoe,Action::Skip);
    fresh_decision(other);
    CHECK(other.on_stage[kOwner] == 1 && !uses(other.seerRobot[kOwner].elfPets[0]) && !uses(pet(other,kOwner)),
          "true caster switch erases old on-stage counter and never creates one on new pet");
    CHECK_EQ(cast(*sibling,0,1).fixed,100,"true fresh caster uses original first amount against actual water replacement");
    const Exact alternate(other);
    for (int count=2; count<=5; ++count) {
        const Exact before(direct.context());
        const auto actual = cast(*fork,count == 2 ? 1 : 0,count);
        if (count == 2) CHECK(actual.ticket == water.ticket && actual.fixed == 2*water.fixed,
                              "same actual hit spends shared counter in alternate carrier; only genuine predator doubles its fixed amount");
        if (count >= 4) CHECK_EQ(actual.fixed,800,"real capped amount doubles after base cap while typed count still advances");
        before.matches(direct.context(),"actual cloned native ramp cannot advance independent state");
        const auto expected = cast(direct,count == 2 ? 1 : 0,count);
        CHECK(actual == expected,"independent real carrier and shared real typed ramp produce exact damage");
        Exact(direct.context()).matches(replay,"actual HP, finite PP, stages, raw timers, exact typed pet storage, buckets, RNG and tape match");
        parked.matches(root,"copy never advances original genuine counter or stage");
        alternate.matches(other,"actual alternate caster and target decisions remain separated");
    }
}
}  // namespace

int main(int,char** argv) {
    clone_audit::load_data(argv);
    test();
}
