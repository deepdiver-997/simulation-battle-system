// 99329 — audit both live halves of 1226, from the original DB carriers 25635
// and 29271. Reference: effect_info[1226], moves[25635,29271], scenario_1540.
#include "clone_audit_harness.h"
#include <primitives/battle_primitives.h>

namespace {
using namespace clone_audit;
using Action = BattleCloneAction;
constexpr int kOwner = 0, kFoe = 1, kEffect = 1226;
constexpr int kFull = 25635, kSimple = 29271, kHigh = 10037, kLow = 10013, kHaste = 20017;
constexpr int kArm = 990167200, kHit = 990167100;
constexpr auto kEnd = State::BATTLE_ROUND_END;
constexpr int kSpeed = static_cast<int>(NumericalPropertyIndex::SPEED);
constexpr unsigned kSeed = 1234;

std::array<SeerRobot, 2> fixture(bool late = false) {
    const auto owner = scenario::make_pet(1,"caster",{kFull,kSimple,kHaste,kHigh,kHigh},late ? 80 : 360,100,10000);
    const auto reserve = scenario::make_pet(2,"caster reserve",{kHaste,kHigh,kHigh,kHigh,kHigh},250,100,8500);
    auto foe = scenario::make_pet(3,"striker",{kHigh,kLow,kHaste,kHigh,kHigh},120,2700,9000);
    foe.numericalBase[NumericalPropertyIndex::SPECIAL_ATTACK] = 80;
    foe.numericalProperties[NumericalPropertyIndex::SPECIAL_ATTACK] = 80;
    foe.damage_resist.fixed_pct = 25;
    const auto other = scenario::make_pet(4,"striker reserve",{kHigh,kLow,kHaste,kHigh,kHigh},100,800,8000);
    const auto empty = PetFactory::create_empty_pet();
    return {SeerRobot({owner,reserve,empty,empty,empty,empty}),
            SeerRobot({foe,other,empty,empty,empty,empty})};
}

const ElfPet& pet(const BattleContext& ctx, int side) { return ctx.seerRobot[side].elfPets[ctx.on_stage[side]]; }
const Skills& move(const BattleContext& ctx, int side, int slot) { return pet(ctx,side).skills[slot]; }

EffectFn check_assembly(const BattleContext& ctx, int slot) {
    const bool full = slot == 0;
    const int value = full ? 300 : 200;
    const auto& s = move(ctx,kOwner,slot);
    CHECK(s.id == (full ? kFull : kSimple) && s.type == SkillType::Attribute && s.power == 0 &&
          s.priority == 0 && s.maxPP == 5 && s.accuracy == (full ? 100 : 95) &&
          s.must_hit && s.critical_strike_rate == 0,"unchanged original move metadata: " << s.id << ' '
          << int(s.type) << ' ' << s.power << ' ' << s.priority << ' ' << s.maxPP << ' ' << s.accuracy << ' '
          << s.must_hit << ' ' << s.critical_strike_rate);
    const std::vector<std::pair<int,std::vector<int>>> expected = full ?
        std::vector<std::pair<int,std::vector<int>>>{{849,{3,3}},{kEffect,{3,value,value}},{191,{4}}} :
        std::vector<std::pair<int,std::vector<int>>>{{191,{3}},{kEffect,{3,value,value}}};
    const auto& hit = s.effectBranches().at(SkillExecResult::HIT);
    const auto& raw = s.rawEffectRecords();
    CHECK(raw.size() == expected.size() && hit.size() == expected.size(),"complete native HIT chain, no co-carrier pruned");
    EffectFn identity = nullptr;
    for (std::size_t i = 0; i < hit.size(); ++i) {
        const auto& [id,args] = expected[i];
        auto bound = std::vector{kOwner,kFoe};
        bound.insert(bound.end(),args.begin(),args.end());
        const auto& e = hit[i].effect;
        CHECK(raw[i].effect_id == id && raw[i].args == args && e.id == id && e.logic &&
              e.args.owned_int_args == bound && !e.args.extra && e.args.owned_vec_offsets.empty() &&
              !Skills::is_parsed_unit_effect(e) && EffectFactory::is_clone_audited(e),"original owned native identity: " << id);
        if (id == kEffect) identity = e.logic;
    }
    CHECK(move(ctx,kFoe,0).id == kHigh && move(ctx,kFoe,0).must_hit && move(ctx,kFoe,0).effectBranches().empty() &&
          move(ctx,kFoe,1).id == kLow && move(ctx,kFoe,1).accuracy == 100 && move(ctx,kFoe,1).effectBranches().empty(),
          "native high and low attacks have no confounding HIT effects");
    check_native(move(ctx,kFoe,2),4,{4,100,2});
    return identity;
}

const ContinuousEffect* end_node(const BattleContext& ctx) {
    const auto& nodes = ctx.skills_effects.at(kEnd,kOwner);
    constexpr auto key = (std::uint64_t{kEffect} << 32) | kEffect;
    const auto it = nodes.find(key);
    if (it == nodes.end() || it->second.isExpired(ctx.roundCount) ||
        it->second.valid_id_ != ctx.round_effect_valid_id[kOwner]) return nullptr;
    return &it->second;
}

void check_slots(const BattleContext& ctx, bool armed) {
    CHECK_EQ(ctx.plugin_storage.size(),armed ? 2u : 0u,"only the two original side-0 1226 slots were written");
    if (!armed) return;
    for (const auto& [key,expected] : {std::pair{kArm,1},std::pair{kHit,0}}) {
        const auto it = ctx.plugin_storage.find(key);
        CHECK(it != ctx.plugin_storage.end() && !it->second.is_opaque() && it->second.get_if<int>() &&
              *it->second.get_if<int>() == expected,"actual 1226 slot " << key << " is typed int " << expected);
    }
}

void check_window(const BattleContext& ctx, int value, EffectFn identity, int cast_round, int bucket_start) {
    const auto* n = end_node(ctx);
    CHECK(n,"actual 1226 ROUND_END bucket has its live sourced node");
    const auto& e = *n->getEffect();
    CHECK(n->owner() == kOwner && n->source_id_ == kEffect && n->scope_ == EffectScope::ON_STAGE &&
          !n->once_ && n->isRoundEffect() && n->getRegisteredRound() == bucket_start && n->getDurationRounds() == 3 &&
          e.id == kEffect && e.logic == identity && EffectFactory::is_clone_audited(e) && !e.args.extra &&
          e.args.owned_int_args == (std::vector{kOwner,kFoe,value,cast_round,3}) &&
          e.args.owned_vec_offsets == std::vector{0} && e.args.owned_vec_sizes == std::vector{5} &&
          e.args.int_args == e.args.owned_int_args.data() && e.args.vec_offsets == e.args.owned_vec_offsets.data() &&
          e.args.vec_sizes == e.args.owned_vec_sizes.data(),"exact owned live identity and original lifetime (cast and bucket anchors)");
    const auto fullstate = nlohmann::json::parse(ctx.getFullStateJson());
    const auto& shown = fullstate.at("skillEffects").at(std::to_string(int(kEnd))+"_p0").at("effects");
    CHECK(std::any_of(shown.begin(),shown.end(),[&](const auto& j) {
        return j.at("sourceId") == kEffect && j.at("effectId") == kEffect && !j.at("invalidated").template get<bool>() &&
               j.at("registeredRound") == bucket_start && j.at("duration") == 3 && j.at("args") == e.args.owned_int_args;
    }),"fullstate exposes the original sourced ROUND_END entry and its payload");
}

// The shared checkpoint assumes no custom slots; compare these two original ints
// and the exact timed nodes explicitly, without changing that harness.
struct Snapshot {
    nlohmann::json state;
    StateTape tape;
    explicit Snapshot(const BattleContext& ctx)
        : state(nlohmann::json::parse(ctx.getFullStateJson())), tape(ctx.tape_) {
        state.erase("uuid");
        state["testRng"] = {ctx.rng().state(),ctx.rng().draw_count()};
        state["testSlots"] = nlohmann::json::array();
        for (const auto& [key,v] : ctx.plugin_storage) {
            CHECK(v.get_if<int>(),"typed storage snapshot");
            state["testSlots"].push_back({key,*v.get_if<int>()});
        }
        state["testTimed"] = nlohmann::json::array();
        for (const auto& [timing,sides] : ctx.skills_effects.all()) {
            for (int side : {kOwner,kFoe}) for (const auto& [key,n] : sides[side]) {
                const auto& e = *n.getEffect();
                state["testTimed"].push_back({int(timing),side,key,n.owner(),n.getRegisteredRound(),
                    n.getDurationRounds(),n.valid_id_,n.source_id_,int(n.scope_),n.once_,e.id,
                    e.args.owned_int_args,e.args.owned_vec_offsets,e.args.owned_vec_sizes});
            }
        }
        std::sort(state["testTimed"].begin(),state["testTimed"].end());
        state["testCounts"] = {ctx.skills_effects.active_round_count(0),ctx.skills_effects.active_round_count(1)};
        CHECK(!tape.overflowed(),"complete real event tape");
    }
    void matches(const BattleContext& ctx, const char* label) const {
        const Snapshot actual(ctx);
        CHECK(actual.state == state,label << ": " << nlohmann::json::diff(state,actual.state).dump());
        CHECK(actual.tape.samples() == tape.samples() && actual.tape.next_seq() == tape.next_seq(),label << ": event tape");
    }
};

struct Choice { Action kind; int index = 0; };
constexpr Choice kSkip{Action::Skip}, kHeavy{Action::SelectSkill,0}, kLight{Action::SelectSkill,1};
constexpr Choice kBoost{Action::SelectSkill,2}, kSwap{Action::ChoosePet,1};
struct Round {
    std::array<int,2> red{}, red_count{}, fixed{}, heal{}, hits{}, swap{}, raw{};
    int fixed_count = 0;
    std::uint64_t draws = 0;
    std::vector<BattleEvent> events;
    bool operator==(const Round&) const = default;
};

Round play(auto& game, Choice a, Choice b) {
    const auto& ctx = game.context();
    fresh_decision(ctx);
    const auto begin = ctx.tape_.samples().size();
    const auto draws = ctx.rng().draw_count();
    const int round = ctx.roundCount;
    int hp[2][6] = {}, pp[2][6][5] = {};
    const std::array choices{a,b};
    const std::array old_stage{ctx.on_stage[0],ctx.on_stage[1]};
    std::array<int,2> used{-1,-1};
    for (int side : {kOwner,kFoe}) {
        for (int p = 0; p < 6; ++p) {
            const auto& elf = ctx.seerRobot[side].elfPets[p];
            hp[side][p] = elf.hp();
            for (int j = 0; j < 5; ++j) pp[side][p][j] = elf.skills[j].pp;
        }
        const auto choice = choices[side];
        if (choice.kind == Action::SelectSkill) used[side] = move(ctx,side,choice.index).id;
    }
    submit(game,kOwner,a.kind,a.index);
    submit(game,kFoe,b.kind,b.index);
    fresh_decision(ctx);
    CHECK_EQ(ctx.roundCount,round+1,"completed one real round");
    Round r;
    r.draws = ctx.rng().draw_count() - draws;
    std::array<int,2> uses{};
    for (std::size_t i = begin; i < ctx.tape_.samples().size(); ++i) {
        for (const auto& e : ctx.tape_.samples()[i].events) {
            r.events.push_back(e);
            if (e.type == EventType::EVENT_SKILL_USED) {
                CHECK_EQ(e.skill_id,used[e.actor],"real selected skill use");
                ++uses[e.actor];
            }
            if (e.type == EventType::EVENT_HIT) ++r.hits[e.actor];
            if (e.type == EventType::EVENT_SWAP) {
                CHECK_EQ(e.switch_cause,0,"real active switch, not a forced stage edit");
                ++r.swap[e.actor];
            }
            if (e.type == EventType::EVENT_HEAL_RESTORED) {
                CHECK(e.target == kOwner && e.state == int(kEnd) && e.amount > 0,"1226 heal landed at ROUND_END");
                r.heal[e.target] += e.amount;
            }
            if (e.type != EventType::EVENT_TAKE_DAMAGE) continue;
            if (e.damage_kind == int(DamageKind::NORMAL)) {
                CHECK(e.target == 1-e.actor && e.amount > 0,"real positive red event");
                r.red[e.target] += e.amount;
                ++r.red_count[e.target];
            } else {
                CHECK(e.damage_kind == int(DamageKind::FIXED) && e.target == kFoe && e.state == int(kEnd) &&
                      e.amount > 0,"only a real fixed damage event at ROUND_END can pay this drain");
                r.fixed[e.target] += e.amount;
                ++r.fixed_count;
            }
        }
    }
    for (int side : {kOwner,kFoe}) {
        const auto choice = choices[side];
        const bool selected = choice.kind == Action::SelectSkill;
        const bool swapped = choice.kind == Action::ChoosePet;
        CHECK(uses[side] == int(selected) && r.hits[side] == int(selected) && r.swap[side] == int(swapped) &&
              ctx.on_stage[side] == (swapped ? choice.index : old_stage[side]),"actions genuinely landed or switched");
        r.raw[side] = ctx.ws.raw_attack_damage[side];
        for (int p = 0; p < 6; ++p) {
            const auto& elf = ctx.seerRobot[side].elfPets[p];
            const int loss = p == ctx.on_stage[side] ? r.red[side]+r.fixed[side]-r.heal[side] : 0;
            CHECK_EQ(hp[side][p]-elf.hp(),loss,"actual red, fixed and heal account for every party slot's HP");
            for (int j = 0; j < 5; ++j) CHECK_EQ(pp[side][p][j]-elf.skills[j].pp,
                int(selected && p == old_stage[side] && j == choice.index),"only the actually selected PP slot spent one");
        }
    }
    CHECK(ctx.effect_arg_faults.empty(),"no carrier argument faults");
    return r;
}

void require_red(const Round& r, int flat, bool zero, const char* label) {
    const int raw = r.raw[kFoe];
    CHECK(raw > 0 && (raw <= flat) == zero,label << ": native raw red=" << raw);
    const int expected = std::max(0,raw-flat);
    CHECK(r.red[kOwner] == expected && r.red_count[kOwner] == int(expected > 0),
          label << ": raw=" << raw << " landed red=" << r.red[kOwner] << " expected=" << expected);
    CHECK(r.fixed_count == 0 && r.heal[kOwner] == 0,label << ": positive pre-flat red forbids drain even when final red is zero");
}

void require_drain(const Round& r, int amount, const char* label) {
    CHECK(r.red == (std::array{0,0}) && r.raw[kFoe] <= 0 && r.fixed_count == int(amount > 0) &&
          r.fixed[kFoe] == amount && r.heal[kOwner] == amount,label << ": actual fixed=" << r.fixed[kFoe]
          << " heal=" << r.heal[kOwner] << " expected=" << amount);
}

void check_drops(const Round& r, State timing, int count) {
    std::array<bool,BattleContext::kAbilityLevelSlotCount> seen{};
    int total = 0;
    for (const auto& e : r.events) {
        if (e.type != EventType::EVENT_STAT_CHANGED || e.target != kFoe || e.state != int(timing)) continue;
        CHECK(e.level_delta == -1 && e.stat_index >= 0 &&
              std::size_t(e.stat_index) < seen.size() && !seen[e.stat_index],"849's real distinct weakened stat slots");
        seen[e.stat_index] = true;
        ++total;
    }
    CHECK_EQ(total,count,"preserve native 849 co-carrier stat drops");
}

void audit_carrier(int slot) {
    const bool full = slot == 0;
    const int value = full ? 300 : 200;
    const Choice cast{Action::SelectSkill,slot};
    Source mother(fixture(),kSeed), red_direct(fixture(),kSeed), tick_direct(fixture(),kSeed), switch_direct(fixture(),kSeed);
    const auto& root = mother.context();
    const auto fn = check_assembly(root,slot);
    for (auto* s : {&mother,&red_direct,&tick_direct,&switch_direct}) {
        auto& ctx = s->context();
        check_slots(ctx,false);
        require_red(play(*s,kSkip,kHeavy),0,false,"unarmed real opening wound");
        const int cast_round = ctx.roundCount;
        const auto armed = play(*s,cast,kHeavy);
        require_red(armed,value,false,"real original cast reduces a later red hit");
        CHECK(armed.draws == (full ? 4u : 1u),"one native attack damage draw plus 849's three stat choices on 25635 only");
        check_drops(armed,State::BATTLE_FIRST_SKILL_EFFECT,full ? 3 : 0);
        CHECK(ctx.is_immune(kOwner,ImmunityType::ANOMALY,State::BATTLE_FIRST_SKILL_EFFECT) &&
              std::any_of(ctx.rule_center_.entries().begin(),ctx.rule_center_.entries().end(),[](const auto& t) {
                  return t.category == RuleCategory::REFLECT && t.target == kOwner && t.source_effect_id == 191;
              }),"191 immunity and reflect remain on the real full carrier");
        check_window(ctx,value,fn,cast_round,cast_round);
        check_slots(ctx,true);
    }
    const int armed_at = root.roundCount-1;
    const Snapshot parked(root);
    auto red = mother.clone(), tick = mother.clone(), switched = mother.clone();
    for (auto* f : {red.get(),tick.get(),switched.get()}) {
        check_slots(f->context(),true);
        check_window(f->context(),value,fn,armed_at,armed_at);
        parked.matches(f->context(),"exact admitted clone including live original slots and node");
    }
    std::cout << "[99329] admitted carrier=" << move(root,kOwner,slot).id << " at round " << root.roundCount << std::endl;

    // Precise callback MUT point: only the already-copied REDUCE_FLAT closure.
    const auto recast = play(*red,cast,kHeavy);
    require_red(recast,value,false,"1226 RED MUT oracle: exact one flat reduction after admitted clone and recast");
    CHECK(recast == play(red_direct,cast,kHeavy),"independent red replay uses the same real skill, event order and RNG draws");
    check_window(red->context(),value,fn,armed_at,armed_at);
    check_slots(red->context(),true);
    Snapshot(red_direct.context()).matches(red->context(),"recast pays PP but retains original arm start and exact state");

    parked.matches(tick->context(),"the red branch did not modify the pending no-hit sibling");
    // Precise tick MUT point: only the already-copied, exact live ROUND_END node.
    const int prior_speed = tick->context().ability_levels[kFoe][kSpeed];
    const auto no_hit = play(*tick,kSkip,kBoost);
    require_drain(no_hit,value-value/4,"1226 TICK MUT oracle: actual 25%-resisted fixed payment and matching recovery");
    CHECK(tick->context().ability_levels[kFoe][kSpeed] == prior_speed+2 && no_hit.draws == 0,
          "different real action: haste takes effect, no red or RNG draw (draws=" << no_hit.draws << ')');
    CHECK(no_hit == play(tick_direct,kSkip,kBoost),"independent no-hit round matches genuine fixed and heal events");
    Snapshot(tick_direct.context()).matches(tick->context(),"alternate genuine no-hit continuation");

    const auto zero = play(*red,kSkip,kLight);
    require_red(zero,value,true,"last active round: positive pre-flat red reduced to zero still sets hit");
    CHECK(zero == play(red_direct,kSkip,kLight),"independent zero-red continuation also suppresses payment");
    check_slots(red->context(),true);
    CHECK(!end_node(red->context()),"old node expires after the third cast-anchored round");
    Snapshot(red_direct.context()).matches(red->context(),"exact zero-red continuation");
    const auto after = play(*red,cast,kHeavy);
    require_red(after,0,false,"natural expiry: genuine recast still cannot re-arm old arm slot");
    CHECK(after == play(red_direct,cast,kHeavy) && !end_node(red->context()),"no hidden regrant on real fourth-round recast");
    check_slots(red->context(),true);
    const Snapshot red_done(red->context());
    Snapshot(red_direct.context()).matches(red->context(),"independent expired continuation");

    const auto foe_swap = play(*tick,kBoost,kSwap);
    require_drain(foe_swap,value,"foe switch: final live payout targets the real unresisted incoming slot");
    check_drops(foe_swap,State::BATTLE_FIRST_BEFORE_SKILL_HIT,full ? 3 : 0);
    CHECK(foe_swap == play(tick_direct,kBoost,kSwap) && !end_node(tick->context()),"real foe switch matches independently, then expires");
    const auto expired = play(*tick,kSkip,kSkip);
    require_drain(expired,0,"the exhausted window pays nothing on the next genuine no-hit round");
    CHECK(expired == play(tick_direct,kSkip,kSkip),"same independent expiration");
    check_slots(tick->context(),true);
    Snapshot(tick_direct.context()).matches(tick->context(),"foe swap and expiry match independently");

    parked.matches(switched->context(),"the owner's pending switch branch is untouched");
    const auto owner_swap = play(*switched,kSwap,kHeavy);
    require_red(owner_swap,0,false,"owner switch: reserve gets no mitigation, no round-end payment");
    CHECK(owner_swap == play(switch_direct,kSwap,kHeavy) && !end_node(switched->context()),"genuine owner switch invalidates the on-stage node");
    check_slots(switched->context(),true);
    Snapshot(switch_direct.context()).matches(switched->context(),"owner switch agrees with independent choice");
    red_done.matches(red->context(),"other branches did not alter the red continuation");
    parked.matches(root,"original branch stays parked across all independent continuations");
    std::cout << "[99329] carrier=" << move(root,kOwner,slot).id << " recast red=" << recast.red[kOwner]
              << '/' << recast.raw[kFoe] << " zero=" << zero.red[kOwner] << '/' << zero.raw[kFoe]
              << " resisted drain/heal=" << no_hit.fixed[kFoe] << '/' << no_hit.heal[kOwner]
              << " switched drain=" << foe_swap.fixed[kFoe] << " expired red=" << after.red[kOwner] << std::endl;
}

void late_cast() {
    Source source(fixture(true),kSeed), direct(fixture(true),kSeed);
    const Choice cast{Action::SelectSkill,1};
    const int r0 = source.context().roundCount;
    const auto fn = check_assembly(source.context(),1);
    for (auto* s : {&source,&direct}) {
        const auto r = play(*s,cast,kHeavy);
        CHECK(r.raw[kFoe] > 0 && r.red[kOwner] == r.raw[kFoe] && r.red_count[kOwner] == 1 &&
              r.fixed_count == 1 && r.fixed[kFoe] == 150 && r.heal[kOwner] == 150,
              "late cast: prior red cannot be reduced or set hit; the tick already pays in the cast round");
        const auto& ctx = s->context();
        check_slots(ctx,true);
        // registeredRound anchors expiry, not the first dispatch of this bucket.
        check_window(ctx,200,fn,r0,r0+1);
    }
    auto f = source.clone();
    const auto& ctx = f->context();
    const Snapshot parked(source.context());
    parked.matches(ctx,"exact late cast clone with later expiry anchor and original typed slots");
    for (int amount : {150,150,0}) {
        const auto r = play(*f,kSkip,kSkip);
        require_drain(r,amount,"late cast: later bucket expiry never extends the original cast-anchored payoff");
        CHECK(r == play(direct,kSkip,kSkip),"same late-cast fixed/heal sequence by independent play");
        check_slots(ctx,true);
        Snapshot(direct.context()).matches(ctx,"same deferred and eventually expired node state");
    }
    CHECK(!end_node(ctx),"deferred node finally expired");
    parked.matches(source.context(),"late branch left original typed arm and absent hit unchanged");
    std::cout << "[99329] late 29271: later bucket anchor, cast and three follow-ups fixed/heal 150,150,150,0" << std::endl;
}
} // namespace

int main(int, char** argv) {
    clone_audit::load_data(argv);
    audit_carrier(0);
    audit_carrier(1);
    late_cast();
    std::cout << "scenario_99329 PASS" << std::endl;
}
