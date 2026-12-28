#ifndef EVENT_CENTER_H
#define EVENT_CENTER_H

#include <algorithm>
#include <deque>
#include <functional>
#include <iostream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#include <effects/battle_callback_copy.h>
#include <effects/spirit_lifecycle.h>
#include <memory>

class BattleContext;

/**
 * EventType - 事件类型
 *
 * 事件是"发生了什么"的声明，由原语在成功路径末尾 emit。
 * 枚举值增长 = 数据扩展，不是新 struct。
 */
enum class EventType {
    EVENT_BREAK,             // 断回合成功（target = 被断方）
    EVENT_DEATH,             // 精灵死亡
    EVENT_CONTROLLED,        // 控场异常施加成功
    EVENT_ANOMALY_APPLIED,   // 任意异常施加成功
    EVENT_HIT,               // 攻击命中
    EVENT_TAKE_DAMAGE,       // 受到伤害结算后
    EVENT_SHIELD_BROKEN,     // 护盾被击破（护盾消失时触发）
    EVENT_ENTER_STAGE,       // 上场
    EVENT_SWAP,              // 换宠
    // **击败对手**（defeat_pet 死亡漏斗 DEFEATED 路径 emit，J323 2026-11-05 补——
    // 此前全库零 emit，S14/S18 两轮复核）：与 EVENT_DEATH **同点成对**发出——
    // DEATH 是"倒下方视角"，本条是"击败方视角"（互补信号面，同一次死亡两条）。
    // 载荷：actor = 击败方、target = 被击败方（**side 0/1**，与 EVENT_DEATH 同口径）、
    // slot = 槽位、cause = 成因（DefeatCause）、state = 当时 FSM 时点。
    // ⚠️ 归因：actor = -1 = 无归因致死（异常/反伤/对账兜底直写）；actor == target =
    // 自毁类（自爆族）——击败族监听方按 `actor == 自己 && actor != target` 过滤。
    // 用途：官方击败族 9 条效果（187/201/218/273/345/349/362/380/525，
    // effect_des 落档见 S18）后续批产注册本事件监听。
    EVENT_OPPONENT_DEFEATED,
    EVENT_SKILL_INVALID,     // 技能无效/未命中（Skills::execute 中 emit，target = 对方）
    // E13 状态窗口族（2026-09-29）：
    EVENT_SKILL_USED,        // 技能**使用**即发（Skills::execute 起点 emit，miss/被封也算
                             // "使用"——469"若对手使用属性技能"字面；actor=使用方，
                             // used_attribute 标记是否属性技）
    EVENT_STAT_BOOSTS_LOST,  // 能力提升被消除/吸取**成功**时发（clear_stat_boosts /
                             // transfer_stat_boosts 成功路径 emit，target = 失去方，
                             // amount = 项数，stat_loss_kind = 0 消除 / 1 被吸取）
    EVENT_ATTACK_BLOCKED,    // 攻击被拦下/归零（apply_resolved_damage 中 final<=0 时 emit）
    // 盔/威/封属**被结算**（真正生效 或 被穿）——RuleCenter::notify 每结算一条拦截条目就 emit。
    // actor = 挂载方(source_owner)，target = 被拦方(user)，amount = 该条目的 source_effect_id，
    // **grant_id = 授予句柄**（`seal_skill` 返回值），**blocked** = true 表示真正生效 / false 表示被穿。
    // 用途：带后续子句的盔的"触发成功则…"（2006「免疫成功则令对手全属性+1」、
    //   2270「触发成功则{X}%令对手{异常}」）——插件按 **grant_id** 精确匹配自己那一条盔。
    // ⚠️ 为什么被穿也要发：**被穿的盔必须能把它的监听器一起撤掉**。否则——
    //   盔A被穿（监听器留下）→ 之后盔B生效 → A/B 两个监听器都触发 → 子句多触发一次。
    //   插件收到**自己 grant_id** 的结算信号时，无论 blocked 与否都该自删；blocked=false 就不执行子句。
    EVENT_SKILL_ARMOR_RESOLVED,
    // 粉伤**结算到本体**（体力真的下降了）。amount = 实际扣血量。
    // ⚠️ 经过护罩抵消后没有剩余就不发——"有没有受到粉伤"在这里就是字面意思：体力降没降。
    //    要看护罩吃掉多少（L338 类2 的检测口径）在管线 DETECT 阶段读 `ctx->resolvedPink.absorbed`。
    // ⚠️ **多段粉每段各发一次**（每次 deal_pink_damage 一段）——阈值类检测（箫澈 2099「受到粉伤
    //    ≥300」）因此天然是"逐段判定"，不需要任何段计数逻辑。
    EVENT_TAKE_PINK_DAMAGE,
    // **预死亡信号**（2026-09-30 死亡模型，用户定稿）：伤害管线（deal_damage 红/真/属、
    // run_pink_damage 粉）落血后**体力≤0**即广播——actor=伤害来源方、target=被打方、
    // damage_kind=本段伤害档位。反应型免死（②范围即时检测族）在回调里写血即自然否决
    // （随后的 defeat_pet 见 hp>0 走 NOT_DOWN）；内核"同归标志"也由它计数。
    // ⚠️ **体力修正通道不发本信号**：自爆 HP_CONSUME/斩杀印记（免死不可见的前提）、
    //    秒杀通道（EVENT_HP_TO_ZERO 自己就是信号面）。
    EVENT_HP_EXHAUSTED,
    // **体力归零原语**（force_hp_to_zero）触发：target = 被归零方、actor = 来源方、
    // amount = 归零前体力。秒杀族（通用特性·瞬杀 1-5 星、技能/魂印秒杀）的统一检测点——
    // 它**不是伤害**（护盾/护罩/减伤不参与），所以不走 EVENT_TAKE_DAMAGE。
    EVENT_HP_TO_ZERO,
    // **消逝**（vanish_spirit）：target = 被消逝方，slot = 槽位。
    // ⚠️ 与 EVENT_DEATH 是**两个事件**：消逝蕴含阵亡但**不是死亡**——死亡可复活、
    //    仍占位仍算背包/场下；消逝不可逆、从所有空间与位置基准剔除。
    //    监听击败/亡语类效果请只认 EVENT_DEATH，避免把消逝当死亡处理。
    EVENT_VANISH,
    // **能力等级变化**（`write_ability_level`：所有改能力等级的路径的**唯一落点**）。
    // target = 等级发生变化的一方（0/1）、stat_index = 能力下标（0=攻击…4=速度、5=体力）、
    // level_after = 变化后的等级、level_delta = 本次变化量（正=提升）。
    // ⚠️ **无 actor**：`stat_change` / `stat_drop` 等原语本身不带归因参数 → actor 恒 -1，
    //    检测方只能判"谁的等级变了"，判不出"被谁改的"（自身增益与对手弱化在此同形）。
    // 用途：**监测能力等级变化的窗口效果**——典型「每回合开始至战斗阶段结束时，若对手存在
    //    高于自身的能力等级则令其变为与自身相同」（混沌魔君索伦森 1011）。
    //    这类效果无法用"在某个时点注册一次"表达：同回合内对方会在**它自己的时点桶**里强化，
    //    而同一 State 的桶按 (owner 0 → owner 1) 定序跑（房主/挑战方判定同源问题）——
    //    先跑的一方看到的是旧等级，压制迟到一拍、**连带影响出手先后**。
    //    事件是唯一的"写后即知"通道 → 挂在本事件上的压制天然与时点定序无关。
    EVENT_STAT_CHANGED,
    // **异常自然到期**（tick_abnormal_statuses 回合扣减点）：target = 到期方、
    // amount = 到期的异常状态 id。⚠️ **只在"剩余回合数归零"的自然到期路径发**——
    //   衍化（转化，不管转出是不是同一异常）/ 效果解除（写 end=0）/ 转移都**不发**。
    //   判据是"机制"不是"结果"：天启星魂星盘族「自身异常状态结束的当回合结束后转动
    //   星盘1刻」按官方实测只认自然耗尽（转化/转移/列奥尼达神谕冻结回合数都转不动星盘，
    //   只有解除能无视神谕——解除后没有异常可"结束"，自然也不会发本事件）。
    EVENT_ANOMALY_EXPIRED,
    // **异常抗性触发**（apply_anomaly 的抗性 roll 命中分支，2026-09-19 套装线圣芒佑界 476）：
    // target = 抵抗方、actor = 施加方、amount = 被抵抗的异常状态 id。
    // ⚠️ 与 EVENT_ANOMALY_APPLIED 的分工：抗性成功路径写的是"免疫异常"(21) 标记并走
    //    emit_anomaly_events（21 也会发 APPLIED）——监听"抗性触发"这件事**不要**靠
    //    盯 21 的 APPLIED（21 还有其他来源，会把别的路径误当抗性）；本事件在抗性
    //    判定分支内直发，语义唯一。典型用途：「自身异常抗性触发时，恢复自身最大体力
    //    的30%」（圣芒佑界套装）。
    EVENT_ANOMALY_RESISTED,
    // **异常免疫成功**（apply_anomaly 的次免/回合类免疫 [3] 与魂免 [5] 命中分支，
    // 2026-09-20 烧伤三精灵线）：target = 免疫成功方、actor = 施加方、
    // amount = 被挡下的异常状态 id。⚠️ 只在**免疫票命中**时发：凝滞(32) 自带的
    // 控制类免疫是状态自保、不消费票，**不发**；抗性成功走 EVENT_ANOMALY_RESISTED，
    // 与本事件互斥（抗性在前，命中即 return，轮不到免疫票）。弹控反弹（免疫成功
    // 且把异常弹回去）同样算免疫成功 → 照发。典型用途：「自身免疫下{0}次受到的
    // 异常状态，每次免疫成功吸取对手{1}点体力」（秘纹护体 effect 2059）。
    EVENT_ANOMALY_IMMUNED,
    // **PP 被效果降低/清零**（pp_reduce / pp_zero_slot 专用原语，2026-09-23 技能批 8 修正线）：
    // target = PP 变化方、actor = 来源方（原语不带归因则 -1）、slot = 槽位（0..4）、
    // amount = 本次该槽的减少量。**逐槽各发一次**（pp_reduce 扫全槽时变化的槽才发）。
    // ⚠️ 只有效果侧的 PP 变化走这里；**用技消耗 PP**（consume_selected_skill_pp）与
    //    嗑药回 PP 不发——监听方语义是"被效果动了 PP"。
    //    直写 `skills[i].pp` 绕过原语 = 绕过事件（存量直写点待逐步收编）。
    // 用途：监听 PP 降低/清除的效果（「对手 PP 被降低时…」一族）。
    EVENT_PP_REDUCED,
    // **先手方技能命中前**（全局锚点，2026-09-23 王之哈莫/重生之翼线）：
    // actor = 即将出手的一方、target = 对方。本回合**第一次**进入命中前时点时发
    // （先手方/后手方两个 BEFORE_SKILL_HIT 去重，见 battleFsm 的 emit 点与
    // ws.before_hit_anchor_fired），emit 后**立即 drain**——监听方（锚点窗口式魂免：
    // 撤旧窗/授新窗/"下回合先手方命中前清零"）必须在先手方该时点桶执行**之前**完成
    // 授票，才能挡住桶内的命中前控。
    // ⚠️ 为什么需要它：动作流程时点桶只跑**行动方** owner，后手方宠物在"先手方命中前"
    //    这个**全局**锚点没有任何自己的桶会跑（TimedBucket::execute_at 按 owner 过滤）——
    //    跨侧锚点历来走事件面（"受击类效果注册在 event 中心"同理由）。
    // ⚠️ emit 点在失效判定（miss/盔）**之前**：语料锚点是"下1次技能**命中前**"——
    //    按字面取"命中结算前"，miss 的技能也推进锚点（待实测翻案则改在命中确认后 emit）。
    EVENT_BEFORE_SKILL_HIT,
    // **体力恢复落地**（heal/heal_amount → heal_impl 统一出口，2026-09-24 精灵王线 K3）：
    // target = 恢复方、amount = **实际**恢复量（0 不发——封回血/减疗吞掉的不算"恢复了"）。
    // ⚠️ 事件是"入队 + 晚 drain"：蛊类"对手每次回血后**插入**真伤"监听方在 drain 里
    //    deal_true_damage——真伤落在该次回血**之后**，与官方"先回血，然后中途插入真伤
    //    扣血"的插入序一致（混沌地王 3516 留魂之蛊首用；"机盖回血→被蛊插死 vs 出手过→
    //    弹死索伦森"两种结局都要能表达）。
    // ⚠️ 吸取（drain_hp）的回血半边也走 heal_impl → 会发本事件（actor=-1）：
    //    吸取 = "恢复了自己的体力"，蛊按 target 过滤天然不会误触。
    EVENT_HEAL_RESTORED,
    // **能力提升被消除/吸取（带归因）**（clear_stat_boosts_as / transfer_stat_boosts_as
    // 专用，2026-09-24 精灵王线 K4）：target = 被消除方、actor = 动手方（消除/吸取技能
    // 的施放方）、amount = 实际消除/搬走的项数（0 不发——"消强未成功"不触发后续）。
    // ⚠️ 为什么不并入 EVENT_STAT_CHANGED：那条**无 actor**（stat_change/stat_drop 原语
    //    不带归因，见其注释），且**逐 stat** 发——"消强成功→插入结算"类（混地"自身强化
    //    被消除或吸取时获得400护盾+1层封邪之嶂"）要的是**一次动作一条事件 + 归因**，
    //    两轴都对不上。老槽保持不动（既有监听方语义不漂移）。
    EVENT_STAT_REMOVED,

    // **异常被转化**（apply_anomaly [6] 转化层命中且施加落地，T5a 2026-10-21）：
    // target = 被转化方、actor = 施加方、amount = **原始入参**异常 id、
    // converted_to = 转化后异常 id（BattleEvent 尾字段）。
    // ⚠️ 只认 [6] 转化层（anomaly_conversion 表把入参改写）：抗性路径 21→Y 的转化
    //    走 EVENT_ANOMALY_RESISTED（各自语义互斥）；免疫/反弹不发（那是 IMMUNED）。
    // 典型用途：4829 卡布达「异常每被免疫/转化 1 次→吸取效果+10%」的"转化"半边
    //（"免疫"半边已有 EVENT_ANOMALY_IMMUNED）。
    EVENT_ANOMALY_CONVERTED,
    // **伤害类免疫票挡下**（红伤 BLOCK 相 / 粉伤 IMMUNE 相，consume_immune 之后，
    // T5b 2026-10-21）：actor = 伤害来源、target = 承伤方、amount = 挡下前的 final、
    // damage_kind = 档位（NORMAL 红 / FIXED·PERCENT·PERCENT_VALUE 粉）。
    // 与 EVENT_ATTACK_BLOCKED 的分工：那条是**结算面**（final≤0 都发，分不出是谁
    // 挡的）；本条只在**免疫票命中**时发——4830 鲨鱼辣椒「对手免疫固定伤害则消除
    // 回合类」的检测点。注意次数型票挡一段只发一次；窗口/永久票每段都发。
    EVENT_DAMAGE_IMMUNED,

    // **低概率异常附加"执行"**（apply_anomaly_impl [2.2] 与随机附加池 ② 两处裁定点，
    // 2026-11-06 梅赫维特永沐线）：施加方**申报过概率**（chance_pct ≥ 0，闸门管道的
    // 结构性前提）且闸门改写后的**实际概率 ≤50%** 即发——官方口径「不论这个控场是否
    // 触发，只要对手打了带有不高于 50% 的控场效果就必定给对手挂曝」，处理发生在
    // 裁定阶段、与是否掷中无关。载荷：actor = 施加方、target = 被施加方、
    // amount = 改写后实际概率、chance_source = 申报来源（ChanceSource 整数值；
    // 永沐按 source_mask 去 Trait 过滤，同亮节票形）。未申报（chance_pct < 0）不发：
    // "闸门一概不问"是本管道的既有契约，事件面与其对齐。典型用途：永沐
    // 「自身位于出战背包时，若对方精灵执行概率不高于 50% 的异常状态附加效果则为
    // 对手附加曝」（K421 / chance_gate grant_yongmu 的检测锚点）。
    EVENT_ANOMALY_ATTACH_LOW_CHANCE,
    // **"受到致死伤害"语义信号**（2026-11-22 圣光灵神SP 2567⑤引入）：
    // 伤害来源方持有"造成的伤害视为致死伤害"语义且目标**未被真致死**（hp 仍 >0）时，
    // 由来源方效果在红/粉结算完成后 emit——让"受到致死伤害则X"族效果（空元事象观测
    // k412、死亡门 k270 等）的 viewed 分支触发并消耗次数。
    // ⚠️ **不要**用它替代 EVENT_HP_EXHAUSTED：那一个是"落血≤0"的预死亡信号，漏斗侧
    //    消费（同归标志/死亡登记）；本条是纯语义信号，目标 hp>0、无死亡处理。
    // ⚠️ 真致死时不发本条（HP_EXHAUSTED 已走正序，避免双触发）；拦截器族（机盖式
    //    DeathInterceptor）是否响应 viewed **口径待实测**，本事件先只服务 watcher 族。
    // 载荷：actor = 伤害来源（视为致死方）、target = 受击方、amount = 本次伤害量。
    EVENT_LETHAL_DAMAGE_TAKEN,
    // 已进入同一击结算、但未再扣血的伤害包。只入 tape，不投递给战斗监听。
    EVENT_DAMAGE_PACKET,
};

struct EventStageIdentity {
    int slot = -1;
    int epoch = -1;

    bool operator==(const EventStageIdentity&) const = default;
};

/**
 * BattleEvent - 事件载荷
 * actor = 发起方，target = 承受方。amount 按事件类型带语义：
 *   - EVENT_TAKE_DAMAGE / EVENT_HIT：伤害量（受高伤/受低伤判断用）
 *   - 其余事件：可忽略
 * payload 先最小化，随需要以数据扩展。
 */
struct BattleEvent {
    EventType type;
    int actor = -1;
    int target = -1;
    int amount = 0;
    // **emit 当时**的 FSM 时点（(int)State；kNoEventState = 未记录）。
    // ⚠️ 为什么要存：事件是"入队 + 晚 drain"的——handler 跑完（其间 generateState 已把
    //    currentState 推到下一状态）才派发给 watcher。回调里读 ctx->currentState 拿到的是
    //    **下一个**状态，判不出"这次伤害是在哪个时点造成的"（如"受到攻击伤害后"要区分
    //    攻击伤害时点 vs 粉伤时点）。emit 点当场把时点记进事件，回调读 ev.state 即可。
    int state = kNoEventState;
    // 规则票据的**授予句柄**（盔事件用；= `seal_skill` 的返回值）。非该族事件为 -1。
    // 用途：同 effect_id 的多条盔互相区分——监听器据此精确匹配"是不是我这条"。
    int grant_id = -1;
    // 盔事件专用：true = 盔**真正生效**（挡住了本次技能）；false = 被穿（penetrable + 穿盔凭证）。
    bool blocked = false;
    // ── 以下为死亡族事件（EVENT_DEATH）扩展字段（**追加在末尾**，别插在中间）──
    // 死亡发生的**槽位**（0..5）。用途：薇尔诗 2513「相邻/隔位精灵死亡」类效果要判
    //   "死的是哪一槽"——只给 side 判不出。非死亡事件为 -1。
    int slot = -1;
    // **伤害分型**（E12 反伤族，2026-09-29，追加在末尾——遵守本 struct 的追加纪律）：
    // EVENT_TAKE_DAMAGE 专用——static_cast<int>(DamageKind)（NORMAL 红伤 / FIXED /
    // PERCENT / PERCENT_VALUE / TRUE / ATTRIBUTE），-1 = 未填。以前三档伤害共用
    // EVENT_TAKE_DAMAGE，事件里分不出"挨的是不是攻击伤害"（砥砺 37 只能就地判
    // kind）；反伤族"受**攻击**时"的过滤只认 NORMAL。两处 emit 点
    // （deal_pink_damage 粉伤路径 / deal_damage 红伤路径）均已带上。
    int damage_kind = -1;
    // 本次倒下的**成因**（DefeatCause 的整数值）。用途：拦截器按成因过滤
    //   （官方 idx=339：消耗全部体力穿所有残留免死、但不穿复活）。非死亡事件为 0。
    int cause = 0;
    // ── 能力等级变化族（EVENT_STAT_CHANGED）扩展字段（**追加在末尾**）──
    int stat_index = -1;   // 能力下标（0=攻击 1=特攻 2=防御 3=特防 4=速度 5=体力）；非该族为 -1
    int level_after = 0;   // 变化**之后**的等级（检测方通常只关心"是不是正等级"）
    int level_delta = 0;   // 本次变化量（正=提升、负=下降）；便于"只认提升"的检测方早退
    // ── E13 状态窗口族（2026-09-29，追加在末尾）──
    // EVENT_SKILL_USED 专用：本次使用的技能是否属性技。
    bool used_attribute = false;
    // EVENT_STAT_BOOSTS_LOST 专用：0 = 被消除 / 1 = 被吸取；-1 = 未填。
    int stat_loss_kind = -1;
    // ── 转化事件（T5a 2026-10-21，追加在末尾——遵守本 struct 的追加纪律）──
    // EVENT_ANOMALY_CONVERTED 专用：转化**后**的异常状态 id；其余事件 -1。
    int converted_to = -1;
    // ── 显示面扩展（2026-10-04 事件带可读性线，追加在末尾）──
    // EVENT_SKILL_USED 专用：本次使用的技能 id/名（emit 点在 Skill 实例成员作用域，直接可得）。
    // 用途：前端事件带"谁使用了哪个技能"与命中动画的技能名标注。非该族事件为 -1/空。
    int skill_id = -1;
    std::string skill_name;
    // ── 概率裁定族（2026-11-06 梅赫维特永沐线，追加在末尾——遵守本 struct 的追加纪律）──
    // EVENT_ANOMALY_ATTACH_LOW_CHANCE 专用：申报来源（ChanceSource 的整数值
    // Skill=0/SoulMark=1/Trait=2/Suit=3）。监听方按它做 source_mask 过滤
    // （永沐排除 Trait 的特性主动毒/被动毒，与亮节票的 source_mask 同语义）。
    int chance_source = -1;
    // ── 换宠成因族（2026-11-21 玄武/混元天尊驱逐线，追加在末尾——遵守本 struct 的追加纪律）──
    // EVENT_ENTER_STAGE / EVENT_SWAP 专用：本次登场/切换的成因（SwitchCause 的整数值
    // ACTIVE=0/DEATH=1/EXPELLED=2；枚举在 spirit_lifecycle.h，与 DefeatCause 同族）。
    // 用途：驱逐键控效果按它过滤——"对方被驱逐下场时…"类监听 ENTER_STAGE + cause==
    // EXPELLED；"主动切换"类效果**不要**改听 ENTER_STAGE：EVENT_SWAP 的语义就是
    // "发生了主动切换"（驱逐/死亡路径均不 emit，battleFsm.cpp 口径注释），天然过滤。
    // 非换宠事件为 -1。
    int switch_cause = -1;
    // 正式 EVENT_DEATH 入队时固定，不受随后复活/死切影响。
    DefeatReactionPolicy defeat_reactions = DefeatReactionPolicy::Normal;
    // 普通红伤在落血时固定双方身份，晚投递时不能追到替补。
    EventStageIdentity actor_stage;
    EventStageIdentity target_stage;
    int nominal_amount = 0;  // EVENT_DAMAGE_PACKET 专用；amount 仍为实扣 0。
    static constexpr int kNoEventState = -999;

    bool operator==(const BattleEvent&) const = default;
};

/**
 * EventWatcher - 事件监听器
 *
 * 注册方声明"当 type 事件发生时，运行 fn"。fn 有两种反应模式：
 * 1. 直接改 BattleContext（即时补偿，如被断反伤）——在 drain 点改值安全。
 * 2. registerEffect 注册到未来时点，等 FSM 自然推进（延迟补偿）。
 *
 * 生命周期：
 * - duration_rounds == 0 永久；>0 窗口（register_round 起算）。
 * - once == true 触发一次后自动移除（断回合补偿的语义）。
 */

// 监听器作用域（与 ContinuousEffect 的 EffectScope 语义一致，独立定义避免跨头耦合）
enum class WatcherScope {
    ON_STAGE,  // 当前场上精灵：切换作废
    TEAM,      // 全队绑定：切换保留，不可被清回合类作废
};

struct EventWatcher {
    EventType type;
    int owner;                                    // 谁注册的（回调里 self 视角）
    int register_round;
    int duration_rounds;                          // 0 = 永久
    bool once;
    WatcherScope scope_ = WatcherScope::ON_STAGE;
    int valid_id_ = 0;   // 注册时从 BattleContext::watcher_valid_id[owner] 复制，切换作废用
    int source_effect_id = 0;   // 登记效果 id（效果显示 G4 债务 #8：0 = 未归属/内核机械）
    // 回调存储用 shared_ptr<const std::function> 而非裸 std::function：
    //   投递时必须"先拿到一份不会被析构的回调"再调用（回调里自删是"下一只/下一次"族
    //   的推荐写法，2026-09-14 曾因 erase 掉正在执行的闭包读到已释放内存）。裸 function
    //   的做法是每次投递**拷贝一份闭包**（每次一次堆分配）；这里改成拷贝 shared_ptr，
    //   闭包本体在注册时分配一次、按引用计数共享——任何 erase 路径（自删 / cleanup /
    //   断回合 / 切换作废）都只会减引用计数，正在执行的闭包依然存活。
    // ⚠️ 本字段类型变更 = 插件可见布局变更（register_watcher 在本头内联）：
    //    kPluginAbiVersion 同步升到 18，插件必须全量重编。
    std::shared_ptr<const std::function<void(BattleContext*, const BattleEvent&)>> fn;
    bool clone_copyable = false;
    bool death_cleanup = false;
    int delivery_group = 0;  // 0 = 独立投递；非零组内回调必须等价且不是 once。
};

/**
 * EventCenter - 事件通道内核
 *
 * 投递策略（已定）：emit 只入队，绝不内联执行 watcher —— 从根上消除重入。
 * FSM 在"每个 State 的效果桶跑完后、推进下一个 State 前"统一 drain 投递。
 * 投递时机对状态机相对位置恒定，消除未知时序；桶迭代安全（drain 在桶之后）。
 *
 * 重入与循环：watcher 内再次 emit 合法（支持事件级联，如 断→击杀→死亡），
 * 进入下一"波"继续投递；一次 drain 最多投递 kMaxWaves 波。若超过波次上限，
 * 说明 watcher 无条件互相 emit 形成反馈环 —— 打印响亮警告并丢弃剩余事件
 * （不静默，便于定位）。不会死锁：波次上限保证有界。
 */
namespace detail {

// 派发期缓冲池（线程内复用，嵌套安全）。
// 为什么需要：drain/deliver 每回合被调用几十次，原先每次都新建一个 deque 波次缓冲和
// 一个 watcher id 快照 vector——按采样归因，事件中心 + 事件队列块合计约占高阶对局
// 每回合 62.7 次堆分配里的 17.8 次。缓冲复用后稳态零分配；语义完全不变（快照迭代 +
// 波次上限 + 抄送顺序都照旧）。
// 嵌套（watcher 回调里再触发 drain/deliver）时退回调用者自己的局部缓冲，不共享。
inline std::deque<BattleEvent>& wave_scratch() {
    static thread_local std::deque<BattleEvent> buffer;
    return buffer;
}
// 线程级 drain 深度：判定"本线程是否已有 drain 在用那块波次缓冲"。
// ⚠️ 不能用 EventCenter 自己的 draining_ 判——同线程上两个上下文交叉 drain
//（例如克隆分支在父对局投递期间推进）会共用同一块缓冲。
inline int& wave_depth() {
    static thread_local int depth = 0;
    return depth;
}
inline std::vector<std::vector<int>>& ids_scratch_pool() {
    static thread_local std::vector<std::vector<int>> pool;
    return pool;
}

// 从池里取一个 id 快照缓冲；池空则用调用者的局部 vector（不分配额外对象）。
class IdsScratch {
public:
    explicit IdsScratch(const std::vector<int>& ids) {
        auto& pool = ids_scratch_pool();
        if (!pool.empty()) {
            owned_ = std::move(pool.back());
            pool.pop_back();
            owned_ = ids;
            ptr_ = &owned_;
            return;
        }
        local_ = ids;
        ptr_ = &local_;
        from_pool_ = false;
    }
    ~IdsScratch() {
        // 两条路径都还池：池是从这里长出来的（第一次派发时池为空 → 用局部缓冲 → 还池），
        // 否则池永远空、每次派发仍旧分配。
        ids_scratch_pool().push_back(std::move(from_pool_ ? owned_ : local_));
    }
    IdsScratch(const IdsScratch&) = delete;
    IdsScratch& operator=(const IdsScratch&) = delete;
    const std::vector<int>& get() const { return *ptr_; }

private:
    std::vector<int> owned_;
    std::vector<int> local_;
    const std::vector<int>* ptr_ = nullptr;
    bool from_pool_ = true;
};

}  // namespace detail

class EventCenter {
public:
    EventCenter() = default;
    EventCenter(const EventCenter&) = delete;
    EventCenter& operator=(const EventCenter&) = delete;

    /**
     * 注册事件监听。
     * @param owner           注册方（self 视角）
     * @param register_round  注册时的回合数（由 BattleContext 传入 roundCount）
     * @param duration_rounds 0 = 永久; >0 = 窗口
     * @param once            触发一次后自动移除
     * @param copy            审计过的回调可随对局复制；跨事件状态应存入 ctx
     * @param delivery_group  非零时，同 type/owner/scope/valid_id 的组成员仅首个有效回调执行
     * @return watcher_id     用于 remove_watcher 手动注销
     */
    int register_watcher(EventType type, int owner, int register_round, int duration_rounds,
                         bool once, std::function<void(BattleContext*, const BattleEvent&)> fn,
                         WatcherScope scope = WatcherScope::ON_STAGE,
                         int valid_id = 0, int source_effect_id = 0,
                         BattleCallbackCopy copy = BattleCallbackCopy::Unverified,
                         int delivery_group = 0) {
        const int id = next_id_++;
        // 闭包在此分配一次，之后投递只拷 shared_ptr（见 EventWatcher::fn 注）。
        watchers_.emplace(id, EventWatcher{type, owner, register_round, duration_rounds,
                                           once, scope, valid_id, source_effect_id,
                                           fn ? std::make_shared<
                                                const std::function<void(BattleContext*, const BattleEvent&)>>(
                                                    std::move(fn))
                                              : std::shared_ptr<
                                                const std::function<void(BattleContext*, const BattleEvent&)>>{},
                                           copy == BattleCallbackCopy::Audited,
                                           /*death_cleanup=*/false, once ? 0 : delivery_group});
        by_type_[type].push_back(id);
        return id;
    }

    // 只用于维护死亡后的场域/生命周期，不用于亡语收益。仍按原注册序投递。
    int register_death_cleanup_watcher(int owner, int register_round, int duration_rounds,
                                       bool once, std::function<void(BattleContext*, const BattleEvent&)> fn,
                                       WatcherScope scope = WatcherScope::ON_STAGE,
                                       int valid_id = 0, int source_effect_id = 0,
                                       BattleCallbackCopy copy = BattleCallbackCopy::Unverified) {
        const int id = register_watcher(EventType::EVENT_DEATH, owner, register_round, duration_rounds,
                                        once, std::move(fn), scope, valid_id, source_effect_id, copy);
        watchers_.at(id).death_cleanup = true;
        return id;
    }

    void remove_watcher(int watcher_id) {
        auto it = watchers_.find(watcher_id);
        if (it == watchers_.end()) {
            return;
        }
        const EventType type = it->second.type;
        watchers_.erase(it);
        auto bit = by_type_.find(type);
        if (bit == by_type_.end()) {
            return;
        }
        auto& ids = bit->second;
        ids.erase(std::remove(ids.begin(), ids.end(), watcher_id), ids.end());
        if (ids.empty()) {
            by_type_.erase(bit);
        }
    }

    /**
     * emit - 只入队，不执行任何代码。
     * 原语在成功路径末尾调用；投递发生在 FSM 的 drain 点。
     */
    void emit(const BattleEvent& event) {
        pending_.push_back(event);
    }

    /**
     * set_delivery_sink - 投递时把事件**同时抄一份**给外部（事件带录制用）。
     *
     * 为什么在投递处抄而不是 emit 处：emit 只入队，可能因为反馈环超波次被丢弃；
     * 抄在投递处，记下来的与 watcher 真正看到的完全一致。
     * 传 nullptr 关闭抄送。抄送是纯观测，不改变任何投递行为。
     */
    void set_delivery_sink(std::vector<BattleEvent>* sink) { sink_ = sink; }

    /**
     * drain - FSM 在 State 桶之后调用，统一投递待处理事件。
     * @param ctx          拥有本 EventCenter 的 BattleContext（传给 watcher fn）
     * @param current_round 当前回合（窗口过期判定）
     */
    void drain(BattleContext* ctx, int current_round) {
        drain(ctx, current_round, nullptr);
    }
    // 重载：额外传入监听器版本号（切换作废判定用；nullptr = 不检查切换作废）
    void drain(BattleContext* ctx, int current_round, const int* watcher_valid_id) {
        if (pending_.empty()) {
            return;
        }
        const bool nested = detail::wave_depth()++ > 0;   // 本线程已有 drain 在跑 → 用局部缓冲
        std::deque<BattleEvent> local_wave;
        std::deque<BattleEvent>& wave = nested ? local_wave : detail::wave_scratch();
        draining_ = true;
        constexpr int kMaxWaves = 8;   // 一次级联链（断→击杀→死亡）合理上限
        int waves = 0;
        while (!pending_.empty() && waves++ < kMaxWaves) {
            // 取当前波次；投递中 watcher 新 emit 的事件进入 pending_，形成下一波。
            // swap 而非 move+新建：pending_ 拿回空缓冲（连同块容量），下一波 emit 不再分配。
            wave.swap(pending_);
            for (const BattleEvent& event : wave) {
                if (sink_ != nullptr) {
                    sink_->push_back(event);
                }
                if (event.type != EventType::EVENT_DAMAGE_PACKET) {
                    deliver(ctx, current_round, event, watcher_valid_id);
                }
            }
            wave.clear();   // 保留块容量供下一波复用
        }
        draining_ = false;
        if (!nested) {
            pending_.swap(wave);   // 把空缓冲（含块容量）还回 pending_，稳态零分配
        }
        --detail::wave_depth();
        if (!pending_.empty()) {
            // 波次上限被突破 → watcher 无条件互相 emit 形成反馈环。响亮报告，不静默丢弃。
            std::cerr << "[EventCenter] drain 超过 " << kMaxWaves
                      << " 波，疑似事件反馈环（watcher 无条件互相 emit）；丢弃 "
                      << pending_.size() << " 个待投递事件。请检查相关 watcher 实现。\n";
            pending_.clear();
        }
    }

    /**
     * cleanup - 移除窗口已过 或 被切换作废的 watcher。
     * 由 BattleContext::cleanup_expired_effects 在回合扣减点统一调用。
     */
    void cleanup(int current_round, const int* watcher_valid_id = nullptr) {
        for (auto it = watchers_.begin(); it != watchers_.end();) {
            const EventWatcher& watcher = it->second;
            const bool window_expired = watcher.duration_rounds > 0
                && current_round - watcher.register_round >= watcher.duration_rounds;
            const bool switch_invalidated = (watcher_valid_id != nullptr)
                && watcher.scope_ == WatcherScope::ON_STAGE
                && watcher.valid_id_ != watcher_valid_id[watcher.owner];
            if (window_expired || switch_invalidated) {
                const int id = it->first;
                const EventType type = watcher.type;
                it = watchers_.erase(it);
                auto bit = by_type_.find(type);
                if (bit == by_type_.end()) {
                    continue;
                }
                auto& ids = bit->second;
                ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
                if (ids.empty()) {
                    by_type_.erase(bit);
                }
            } else {
                ++it;
            }
        }
    }

    void clear_all() {
        watchers_.clear();
        by_type_.clear();
        pending_.clear();
    }

    //--- 「被击败效果失效」压制位（百罗鬼帝 2085 诅咒包，2026-09-22）---
    // 语义与生命周期见 BattleContext::set_defeat_effects_suppressed（本类只是
    // 存放位：deliver 的死亡监听门与 execute_registered_actions 的时点桶门都读它）。
    bool defeat_effects_suppressed[2]{};

    int watch_count(EventType type) const {
        auto it = by_type_.find(type);
        return it == by_type_.end() ? 0 : static_cast<int>(it->second.size());
    }

    bool has_watchers(EventType type) const {
        return watch_count(type) > 0;
    }

    // 显示面只读访问（效果显示gate规范 §4 G3 快照效果摘要，2026-11-23）：
    // j5_arm 族的"N 回合窗口"住在 watcher 里（不在时点桶、不在 RuleCenter）——
    // 它们是驻留显示态，快照摘要必须能枚举。回调 fn 不可序列化，只出窗口维度
    // （type/owner/register_round/duration/once/scope/valid_id），与桶条目
    // "数据面只出原始维度、名字客户端解析"同纪律。
    const std::unordered_map<int, EventWatcher>& watchers() const { return watchers_; }
    bool quiescent() const noexcept { return !draining_ && pending_.empty(); }

private:
    friend class BattleClone;
    // 把单个事件投递给其类型的所有 watcher。
    // watcher_valid_id: 监听器版本号数组（切换作废判定）；nullptr = 不检查
    void deliver(BattleContext* ctx, int current_round, const BattleEvent& event,
                 const int* watcher_valid_id) {
        auto it = by_type_.find(event.type);
        if (it == by_type_.end()) {
            return;
        }
        // 快照 id 列表：投递过程中 watcher 可能增删（缓冲复用，见 detail::IdsScratch）
        const detail::IdsScratch ids_snapshot(it->second);
        // 共组认领只活在本次投递；等值的下一条事件/嵌套 drain 有自己的组。
        using Group = std::tuple<int, int, WatcherScope, int>;
        std::vector<Group> delivered_groups;
        for (int wid : ids_snapshot.get()) {
            auto eit = watchers_.find(wid);
            if (eit == watchers_.end()) {
                continue;
            }
            EventWatcher& watcher = eit->second;
            if (watcher.duration_rounds > 0
                && current_round - watcher.register_round >= watcher.duration_rounds) {
                continue;  // 窗口已过，等待 cleanup 移除
            }
            // ON_STAGE 监听器：切换作废（valid_id 不匹配则跳过）
            if (watcher.scope_ == WatcherScope::ON_STAGE
                && watcher_valid_id != nullptr
                && watcher.valid_id_ != watcher_valid_id[watcher.owner]) {
                continue;
            }
            // 「被击败效果失效」门（defeat_effects_suppressed，百罗鬼帝 2085 诅咒包，
            // 2026-09-22）：倒下方自己的死亡监听不再投递 = 其"被击败时"亡语无法触发。
            // 只压"监听者 == 倒下方"的 watcher（击杀方挂的死亡监听——如帝君之殒、
            // 阿尔忒弥斯击败获取——照常投递）。⚠️ 压制位放在 EventCenter 自己身上
            // （而不是 BattleContext 字段）：本头被 suit_lib 等只有前置声明的 TU 包含，
            // deliver 不能解引用不完整类型。
            if (event.type == EventType::EVENT_DEATH
                && event.target >= 0 && event.target <= 1
                && defeat_effects_suppressed[event.target]
                && watcher.owner == event.target) {
                continue;
            }
            if (event.type == EventType::EVENT_DEATH
                && event.defeat_reactions == DefeatReactionPolicy::CleanupOnly
                && !watcher.death_cleanup) {
                continue;
            }
            // ⚠️ once 提前拷贝：fn 内部可能自删（remove_watcher 自身 id）——删除后
            //    watcher 引用悬垂，不能再读其成员。"回调内自删"是"下一只/下一次"类
            //    监控的推荐写法（once=true 无法做"过滤后才算触发"）。
            const bool once = watcher.once;
            // ⚠️⚠️ **必须先把回调抓在自己手里再调**：回调内自删会 erase 掉 watchers_ 的条目，
            //    若直接引用表内对象，闭包存储会在执行中被析构——之后读任何捕获变量都是读
            //    已释放内存（表现为捕获值与注册时不一致、行为随机；2026-09-14 踩过：effect
            //    2006 的"盔生效→对手全属性+1"里 self/opp 读成垃圾）。
            //    现在 watcher.fn 是 shared_ptr<const std::function>：这里只拷一次引用计数，
            //    闭包本体不会被任何 erase 路径在执行中销毁，投递路径零堆分配。
            // 共组投递：同一条事件、同一 owner/scope/valid_id 只调用一次组回调
            //（组成员回调必须等价且非 once；注册入口已对 once 强制退化为独立投递）。
            if (watcher.fn && *watcher.fn && watcher.delivery_group != 0) {
                const Group group{watcher.delivery_group, watcher.owner, watcher.scope_, watcher.valid_id_};
                if (std::find(delivered_groups.begin(), delivered_groups.end(), group) != delivered_groups.end()) {
                    continue;
                }
                delivered_groups.push_back(group);
            }
            const auto fn = watcher.fn;
            if (fn && *fn) {
                (*fn)(ctx, event);
            }
            if (once) {
                remove_watcher(wid);
            }
        }
    }

    std::unordered_map<int, EventWatcher> watchers_;          // id -> watcher
    std::unordered_map<EventType, std::vector<int>> by_type_; // type -> watcher ids
    std::deque<BattleEvent> pending_;                         // 待投递事件队列
    std::vector<BattleEvent>* sink_ = nullptr;                // 投递抄送目标（事件带）
    bool draining_ = false;                                   // 是否正在 drain（日志/调试定位用）
    int next_id_ = 1;
};

#endif // EVENT_CENTER_H
