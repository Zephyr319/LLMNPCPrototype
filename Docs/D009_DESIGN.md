# D-009 实现设计：挂起计划池与裁决

状态：设计已确认；第一刀已实现并通过 C++/UHT 编译，等待 PIE 回归。2026-11-14。
对应 `Docs/DECISIONS.md` 的 D-009。本文同时记录最终设计和分阶段实现中的临时规则。

## 1. 现状（改动的出发点）

- 只有一个 `ActivePlan`（`NPCAutonomyComponent.h`），挂起相关状态散在组件成员里：
  `PlanSuspendedWorldTime`、`bSuspendedPlanReleased`、`UnfinishedWaterPlantID`、`UnfinishedWaterSinceWorldTime`。
- 被打断时 `SuspendOrDiscardPlan` 当场决定挂起还是丢弃（`ShouldSuspendActivePlan`：浇水且花还缺水、坐下聊天、
  已挂起的计划会保留，其余视挂念竞争开关而定）。
- 恢复前 `ResolvePlanCompetition` 用公式裁决：挂念分低于 30 丢弃，被别的花或疲劳高出 10 分丢弃，否则恢复。LLM 不参与。
- 玩家明确要求收桌时（`RequestExplicitCleanup`，约 1137 行）直接 `ClearActivePlan`，挂起的日常计划被**无条件抹掉**。
  LLM 新计划落地时（约 7742 行）也会直接覆盖 `ActivePlan`。
  → 这两处正是"多个计划同时挂起"在现有游戏里自然出现的地方：比如浇水被打断 → 客人要求收桌 → 现在浇水计划就丢了。
- 台词与执行不一致（PIE 第 2 轮）：策略回复里的即时动作先派发、后播台词，但派发结果没有回传，失败了台词照播。

## 2. 数据结构

新增到 `NPCAutonomyTypes.h`：

```cpp
UENUM() enum class ENPCPlanGate : uint8 { Invalid, Blocked, StepsBroken, Ready };
UENUM() enum class ENPCPlanOutcome : uint8 { Resume, KeepSuspended, Abandon, Replan };
USTRUCT() struct FNPCSuspendedPlan
{
    int32 PlanId;                    // 自增，日志与 LLM 输入里引用它
    FNPCAutonomyPlan Plan;           // 目标、步骤、当前步、承诺度、触发原因
    FString InterruptionReason;
    double SuspendedAtWorldTime;
    FString UnfinishedWaterPlantID;  // 从组件成员搬进来，每个计划自带
    double UnfinishedWaterSinceWorldTime;
    bool bReleased;                  // 原 bSuspendedPlanReleased（等点单时客人放行）
    int32 ResumeCount;
    ENPCPlanGate LastGate;
    FString LastGateReason;
    float LastConcernScore;
    ENPCPlanOutcome LastOutcome;
};
```

`ENPCPlanArbitrationMode` 将在接入 LLM 裁决时新增，不属于第一刀。

组件里：
- 保留 `ActivePlan` 作为**前台计划**（146 处引用不动）。
- 新增 `TArray<FNPCSuspendedPlan> SuspendedPlans`，容量 `MaxSuspendedPlans = 3`（可在编辑器改）。
- 挂起 = 把 `ActivePlan` 连同那几项状态移入池子并清空前台；恢复 = 移回前台。
  `ActivePlan.Status == Suspended` 这种状态不再长期存在，原来读它的地方改为"池子非空"。

## 3. 何时进池、何时裁决

**进池**（2026-11-14 修订：按剩余步骤的动作类别判断，不再只看 LLM 给的 `medium/low`）：
- 从当前步骤往后，剩余步骤里有 `Task` 或 `bRequiredTaskStep`：进池（受 `bResumeTaskPlansAfterService` 控制，默认开）。
- 正在浇水且目标仍缺水：进池。
- 剩余步骤有 `Preference` 且承诺度为 `medium`：进池。
- 因 `player_requested_social_seat` 被打断：剩余步骤有 Task 或 Preference 才进池。
- 剩余只有 `Leisure` / `Expression`：即使标成 `medium` 也不进池，被打断就自然结束。
- `end_play`、`autonomy_disabled`：不保留。

辅助函数 `GetRemainingPlanStepCategories` 统一检查剩余步骤类别，不按动作 ID 写分支。

**坐下聊天的结束语义**：她已经真正坐下、进入同坐会话（`SocialSeatSession`）后，玩家离座（`player_left_social_seat`）
视为正常的社交结束：起身动画完成后 `sit_with_player` 按成功完成，计划推进到下一步，不进池。
接近途中、等待许可、入座失败，或被服务等其他原因强制中断时，不算成功，照旧挂起。

**恢复失败**：恢复的步骤没能启动时，计划以挂起前的原记录放回池中，`ResumeFailureCount + 1`，
Gate 设为 Blocked（`resume_retry_cooldown`），在 `SuspendedPlanResumeRetrySeconds`（默认 5 秒）之后才重新参加竞争。
`ResumeCount` 与 `TotalPlansResumed` 只在步骤真正启动后才增加；每次尝试另计 `ResumeAttemptCount`。

**许可**：玩家明确邀请她坐下（策略层语义决策为 `sit_opposite_player`，或本地执行坐对面请求）时记录一次结构化许可
（`GrantPlayerSeatConsent`，有效期 `PlayerSeatConsentValidSeconds` 默认 90 秒）。有效期内开始的 `sit_with_player`
直接入座，不再询问；真正入座时消耗这次许可。若池里正好有一个停在 `sit_with_player` 的计划，玩家邀请时直接以该计划的步骤入座。
不使用中文关键词匹配。

第一刀在池满时临时淘汰挂念分最低的计划并记录 `capacity_eviction`；接入 LLM 后，容量取舍改由裁决完成。

**不再无条件抹掉**：`RequestExplicitCleanup` 和 LLM 新计划落地时，如果前台有计划，先挂起进池，而不是 `ClearActivePlan`。

**裁决点**（池子非空时）：
1. 现有的恢复检查处（`TickComponent` 约 593–640 行，替换 `ResolvePlanCompetition` 调用）。
2. 前台计划完成或被清除之后。
3. 准备请求新的日常计划之前（`ShouldRequestNewDecision` 为真时）：先裁决池子；如果没有恢复任何计划，再走原来的新计划请求，
   并把池子摘要放进新计划的上下文，让它知道还有哪些事挂着。

等点单阶段（`WaitingForOrder` 且未放行）不裁决，保持现在的行为。

## 4. 本地硬门（每个计划一个 Gate）

全部复用现有判断，不新造规则：

| Gate | 判定来源 | LLM 可选 |
| --- | --- | --- |
| Invalid | 浇水目标已不缺水或消失（`ValidateWaterStepForResume`）；需要玩家的计划而玩家已离开（快照 `player.present=false`） | 无，本地直接放弃 |
| Blocked | 服务状态不允许自主活动（`IsServiceStateAutonomyAllowed`）；等点单未放行 | 继续挂起 / 放弃 |
| StepsBroken | 目标仍有效，但当前步骤不可执行（`GetActivityUnavailableReason` 非空，如座位被占、精力不足） | 重新规划 / 继续挂起 / 放弃 |
| Ready | 其余 | 全部四种 |

每个 Gate 附一个原因字符串，进日志也进 LLM 输入。

## 5. 打分与本地默认建议

- `ComputePlanConcern` 改为接收一个 `FNPCSuspendedPlan`（不再读组件成员），公式和参数不变：
  （承诺度基础分 + 任务步骤加分）× 挂起时长衰减 + 对象需要度（浇水用那盆花的缺水挂念）。
- 池中计划彼此比较，同时沿用现有的植物和疲劳挂念作为外部竞争证据；没有新增需求或情绪公式。
- 第一刀的临时本地规则：Invalid 直接放弃；Blocked 和 StepsBroken 保留；Ready 中选分数最高者，达到现有保留线且
  没有被植物或疲劳高出 10 分时恢复。低分计划只是继续挂起，不再因低于 30 分而自动删除。
- 最终规则中，分数只生成“本地默认建议”和兜底，不直接决定放弃；LLM 可在硬门允许范围内推翻建议。

## 6. LLM 裁决

**跳过条件**（D-009）：池里只有一个计划、它是 Ready、本地默认建议是恢复 → 不调 LLM，直接恢复。

**新请求类型** `ULLMClient::SendPlanArbitrationMessage(ContextJson)`，事件驱动、每个裁决点最多一次。

输入（JSON）：
- `situation`：快照（`BuildContext` 的 planning 用途）——服务阶段、玩家姿态/区域/活动、NPC 位置。
- `npc`：精力、无聊、情绪、最近评估的记忆。
- `recent_dialogue`：最近 2–3 轮玩家与她的对话（来自 `ULLMClient::ConversationHistory`）。
  这是公式看不到、LLM 才能用的关键证据，例如"你先去忙吧""待会儿再浇"。
- `concerns`：现有挂念列表。
- `plans[]`：`id, goal, steps, current_step, commitment, interrupted_by, suspended_seconds, gate, gate_reason,
  allowed_outcomes`；C 组额外给 `score, score_breakdown, local_default`，B 组不给这三项。

输出：
```json
{"decisions":[{"id":3,"outcome":"resume|keep|abandon|replan","reason":"short"}],
 "resume_id":3, "surface_thought":"短い日本語の意図 or 空"}
```

**本地校验**：
- 每个计划的 outcome 必须在它的 `allowed_outcomes` 内，否则该计划用本地默认。
- 最多恢复一个；多于一个时只取 `resume_id`，其余视为继续挂起。
- 缺失的计划用本地默认；JSON 无法解析或超时 → 全部用本地默认，记 `arbitration_fallback`。

**重新规划**：调用现有新计划请求，上下文里加 `replan_for: {goal, completed_steps, gate_reason}`，
LLM 返回新步骤后以原目标和原 `PlanId` 回到前台。失败则继续挂起。

**日志**（研究事件 `plan_arbitration`，一次裁决一条）：每个计划的 gate、score、local_default、chosen、
`overridden = (chosen != local_default)`、reason、mode、是否跳过 LLM。这就是"LLM 推翻本地建议的比例"的数据来源。

## 7. 台词与执行结果一致（PIE 第 2 轮的失败）

- 策略回复里的即时动作（`timing = immediate / before_speech`）本来就先于台词派发，结果在同一帧可知。
- 新增结果回传：执行端（`NPCActionQueueComponent::HandleStrategyAction` 及其调用的 `RequestSitOppositePlayer` 等）
  在拒绝或启动失败时调用 `ULLMClient::ReportImmediateActionResult(RequestId, ActionType, bSuccess, Reason)`。
- 派发结束后若有失败：不播原台词，改为请求一句更正回复（复用 `RequestAutonomyUtterance`，意图
  `explain_action_not_possible`，带失败原因；LLM 失败时才用兜底句）。代价是多一次请求、约 2–3 秒延迟。
- 事前预防：对话上下文增加 `sit_opposite_available` 及原因（与执行端用同一个判断函数），减少 7a 那种
  "快照说没坐、LLM 仍答应"的情况。
- 范围：只处理即时动作；`after_speech` 动作的失败先只记日志。
- 待查：PIE 第 2 轮 17:52:49 `RequestSitOppositePlayer` 返回 `Started=false` 的具体原因（日志未写），实现时补日志。

## 8. 对照条件

`ENPCAutonomyComponent::PlanArbitrationMode`：
- **A LocalOnly**：执行本地默认建议，不调 LLM。（与现在的 `ResolvePlanCompetition` 等价，但适用于整个池子）
- **B LLMOnly**：调 LLM，不给分数与默认建议。
- **C ScoresAndLLM**：本方案。

新增控制台命令 `Cafe.Arbitration <local|llm|full>`。现有 `Cafe.Condition baseline|full` 如何映射待你决定（见第 10 节）。

## 9. 显示与调试

- P 面板：计划区下方显示挂起计划池（id、目标、Gate、分数、上次结果、恢复/失败次数）；加载实验场景时多一行
  `Experiment / Seed / Frozen / Injected Plans`，注入的计划标 `[实验]`。
- 场景注入器（2026-11-14，仅研究用，尚未编译）：`Cafe.PlanPool.Scenario.List / Load <id> [seed] / Show /
  Resolve local [dryrun|execute] / Reset`；`Resolve llm|hybrid` 预留，输出 Not implemented。场景只构造输入，
  硬门、分数和本地裁决均调用生产函数（`ComputePlanPoolLocalDecision` 只读、`ApplyPlanPoolLocalDecision` 执行）。
  细节见 `CURRENT_TASK.md`。

## 10. 实现顺序（每刀单独编译 + PIE）

1. **池子 + 硬门 + 临时本地恢复 + 日志**：已实现并编译通过。PIE 第 1 次暴露的 6 个问题已修复（进池规则、
   坐下聊天结束语义、重复许可、恢复失败冷却、P 面板日志刷屏、分数与明细一致），**修复已编译通过，尚未 PIE**。收桌请求不再抹掉持久计划；每个计划携带
   浇水目标、挂起时间和玩家放行状态；P 面板显示池子、Gate、分数和结果。快照及两类 LLM 上下文也能看到挂起计划。
2. **LLM 裁决 + 校验 + 兜底 + 重新规划 + 推翻日志**（B/C 组）。文件：加上 `LLMClient.h/.cpp`。
3. **台词与执行结果一致**。文件：`LLMClient.cpp`、`NPCActionQueueComponent.cpp`、`NPCAutonomyComponent.cpp`。
4. **模式开关与实验命令**。文件：`CafeExperimentCommands.cpp`。

## 11. 已确定与待定

- 已确定：LLM 可以推翻悬殊分数；只有“单个 Ready 计划且本地默认也是恢复”时跳过 LLM；低分不自动丢弃。
- 已确定：是否入池按剩余步骤的动作类别 + 承诺度判断（见第 3 节）；纯休闲 / 表现计划即使 `medium` 也不入池。
- 已确定：本地只硬性放弃 Invalid；其余结果由后续 LLM 裁决，非法或超时输出回退到本地默认。
- 待定：`Cafe.Condition` 与三种实验模式的最终映射，以及第 7 节更正回复是否接受额外一次 LLM 调用。
