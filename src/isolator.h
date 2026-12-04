#pragma once

#undef UNICODE
#undef _UNICODE

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "priority_matrix_data.h"


namespace ati {

// コアトポロジー情報 (QITuner 準拠)
struct CoreInfo {
  int logicalIndex;
  BYTE efficiencyClass;
  std::string label; // "P0", "P1", "E4", "E0", "#0" 等
};

class CpuTopology {
public:
  static std::vector<CoreInfo> GetCpuCores();
  static bool CheckIfAllECoresCpu();
  static int GetSystemCoreCount();
};

// 1つの監視対象プロセスに対する設定・状態
struct ProcessRule {
  std::string processName;     // 実行ファイル名 (例: "mpv.exe")
  int audioCore;               // 隔離先コア番号 (代表コア #0 始まり、例: 3)
  DWORD_PTR audioAffinityMask; // 隔離先オーディオコアマスク (0:
                               // audioCoreから単一生成、複数コア指定可)
  int audioPriority; // オーディオスレッド適用優先度 (デフォルト: -15 /
                     // THREAD_PRIORITY_IDLE)
  DWORD_PTR normalAffinityMask = 0; // 通常スレッド退避先マスク (0:
                                    // Global設定のnormalAffinityMaskを自動継承)
  DWORD processPriorityClass = NORMAL_PRIORITY_CLASS; // プロセス優先度クラス

  // 監視除外・ペンディングフラグ
  // (チェックONで監視・アイソレートから除外、デフォルト: false)
  bool isBypassed = false;
  // appType アプリ種別判定 (0: 未判定/audiodg/lsass, 1: 非Chromium, 2: Chromium系, 3:
  // DAW型高負荷, 4: Roon専用, 5: Voicemeeter専用)
  int appType = 0;
  std::vector<DWORD> activeAudioTids; // 検出・確定されたオーディオスレッドID群 (スロット順)
  std::vector<DWORD_PTR> audioSlotMasks; // 各スロット用の個別隔離先コアマスク (空の場合は audioCores / audioCore を使用)
  std::vector<int> audioCores; // 各スレッド用の個別隔離先コア番号 (空の場合は audioCore を使用)
  std::vector<int> audioPriorities; // 各スレッド用の個別適用優先度 (空の場合は audioPriority を使用)
  std::vector<bool> slotBypassed; // 各スロット用の個別バイパスフラグ (マルチスロット用)
  std::unordered_set<DWORD> suspendedAudioTids; // 個別スレッド一時停止管理セット
  int multiSearchPhase = 0; // 複数スロット探索フェーズ (0:未開始/完了, 1:Searching...2秒, 2:Standby 3..1(3秒×3回), 4:sleeping...)
  int multiSearchTurns = 0;       // Phase 1: 残りターン数 (2秒), Phase 2: 残り回数 (3..1)
  size_t lastIdentifiedCount = 0; // 前回確認時の確定オーディオスレッド数
  bool multiSearchSleeping = false; // 3秒×3回経過しても未確定枠が残る場合の休眠フラグ
  ULONGLONG multiSearchLastCheckTick = 0; // Phase 2 前回検査時刻 (GetTickCount64)
  double cyclesDelta = 0.0; // 個別 Cycles Delta 走査閾値 (M/s, 0.0: Global継承)
  DWORD audioServicePid =
      0; // Chromiumモード: 特定済み Audio Service の PID (ランタイムのみ)

  // リアルタイム動的状態 (GUI表示用)
  DWORD applyCount = 0; // 累計再生スレッド隔離回数
  int currentThreadCount =
      0; // 検出された総スレッド数 (アフィニティ制御対象スレッド規模)
  std::string detectedThreadName =
      "";                   // 検出された再生スレッド名 (例: "ao/wasapi")
  DWORD activePid = 0;      // 検出中のプロセスID (0: 未起動)
  DWORD activeAudioTid = 0; // 検出・隔離中のオーディオスレッドID
  bool isAudioThreadSuspended =
      false;              // オーディオスレッド手動一時停止(テスト検証)中か
  bool isRunning = false; // 現在稼働中か
  bool isAudioIsolated =
      false; // オーディオスレッド検出・通常スレッド退避完了か
  bool hasIntruderThreads =
      false; // オーディオ専有コアへの侵入・同居スレッドを検知・制圧中か
  bool wasHalfAutoPromoted =
      false; // Half-Isolated判定によるLowest(-2)への自動昇格が実行済みか
  bool chromiumScanAttempted =
      false; // Chromium起動時/Bypass復帰時のAudioService特定走査を試行済みか(未特定時は sleeping... へ移行し毎秒走査を抑止)
  std::vector<int> actualAudioBasePriorities; // 各スロットの実際の物理 Dynamic Priority (Dyn Pri)
  std::vector<int> actualThreadRelativePrios; // 各スロットの実測相対優先度 (GetThreadPriority)
  std::vector<bool> resetPriorityToZeroRequested; // 相対0 (Normal) へのワンショットリセット要求
  std::vector<bool> normalPrioForceApplied; // ピッカーにより相対0 (Normal) を明示適用済みか (true時は淡緑背景を解除し白に戻す)
  std::vector<int> prioPollTurns; // 実prio取得ステージ (0:未取得->確定直後1回目, 1:3秒後2回目待ち, 2:完了)
  std::vector<ULONGLONG> prioRefetchTicks; // 2回目再取得予定時刻 (GetTickCount64() + 3000ms)
  bool processPriorityModified = false; // Col 3 (Process Priority) が明示変更済みか (false時は淡緑背景・OS未アタッチ)
  DWORD actualProcessPriorityClass = NORMAL_PRIORITY_CLASS; // 実測プロセス優先度クラス (GetPriorityClass)

  // 新探索フロー状態管理 (AppType: 1, 3)
  int searchPhase = 0; // 0: 未開始/確定完了, 1: Searching...(2秒),
                       // 2: Standby 3..1 (3秒ターン×3回), 4: sleeping...
  int searchTurns = 0; // Phase 1: 残りターン数 (2秒), Phase 2: 残り検査回数 (3..1)
  ULONGLONG searchLastCheckTick = 0; // Phase 2 前回検査時刻 (GetTickCount64)

  // 定常状態の 3 秒周期監視ゲート管理 (AppType 0, 2 以外)
  int steadyWaitTurns = 0;         // 定常時の残りスキップターン数
  int postIsolationGraceTurns = 0; // 隔離直後・UI操作直後の 500ms 即応維持ターン数

  // ── KISS-2 / DRY-4: スロットアクセサ＆ベクタ初期化・キャッシュ管理ヘルパー ──
  int GetSlotPriority(size_t slot = 0) const {
    return (slot < audioPriorities.size()) ? audioPriorities[slot] : audioPriority;
  }

  void SetSlotPriority(size_t slot, int prio, size_t requiredSlots = 0) {
    size_t need = (requiredSlots > slot + 1) ? requiredSlots : (slot + 1);
    if (audioPriorities.size() < need) {
      audioPriorities.resize(need, audioPriority);
    }
    audioPriorities[slot] = prio;
    if (slot == 0) {
      audioPriority = prio;
    }
  }

  int GetSlotCore(size_t slot = 0) const {
    return (slot < audioCores.size()) ? audioCores[slot] : audioCore;
  }

  DWORD_PTR GetSlotAffinityMask(size_t slot = 0) const {
    if (slot < audioSlotMasks.size() && audioSlotMasks[slot] != 0)
      return audioSlotMasks[slot];
    if (slot < audioCores.size())
      return (static_cast<DWORD_PTR>(1) << audioCores[slot]);
    if (audioAffinityMask != 0)
      return audioAffinityMask;
    return (static_cast<DWORD_PTR>(1) << audioCore);
  }

  bool IsSlotBypassed(size_t slot, bool isMulti) const {
    return isMulti ? (slot < slotBypassed.size() && slotBypassed[slot]) : isBypassed;
  }

  bool IsSlotNormalForceApplied(size_t slot) const {
    return slot < normalPrioForceApplied.size() && normalPrioForceApplied[slot];
  }

  void SetSlotNormalForceFlags(size_t slot, bool enabled, size_t requiredSlots = 0) {
    size_t need = (requiredSlots > slot + 1) ? requiredSlots : (slot + 1);
    if (resetPriorityToZeroRequested.size() < need)
      resetPriorityToZeroRequested.resize(need, false);
    if (normalPrioForceApplied.size() < need)
      normalPrioForceApplied.resize(need, false);
    resetPriorityToZeroRequested[slot] = enabled;
    normalPrioForceApplied[slot] = enabled;
  }

  void EnsureSlotVectors(size_t requiredSlots) {
    if (audioPriorities.size() < requiredSlots)
      audioPriorities.resize(requiredSlots, audioPriority);
    if (resetPriorityToZeroRequested.size() < requiredSlots)
      resetPriorityToZeroRequested.resize(requiredSlots, false);
    if (normalPrioForceApplied.size() < requiredSlots)
      normalPrioForceApplied.resize(requiredSlots, false);
    if (actualAudioBasePriorities.size() < requiredSlots)
      actualAudioBasePriorities.resize(requiredSlots, 0);
    if (actualThreadRelativePrios.size() < requiredSlots)
      actualThreadRelativePrios.resize(requiredSlots, 0);
    if (prioPollTurns.size() < requiredSlots)
      prioPollTurns.resize(requiredSlots, 0);
    if (prioRefetchTicks.size() < requiredSlots)
      prioRefetchTicks.resize(requiredSlots, 0);
  }

  void ClearDynamicPriorityCache(int targetSlot = -1, bool clearRelative = true,
                                 bool clearNormalForce = false) {
    if (targetSlot < 0) {
      std::fill(actualAudioBasePriorities.begin(), actualAudioBasePriorities.end(), 0);
      if (clearRelative) {
        std::fill(actualThreadRelativePrios.begin(), actualThreadRelativePrios.end(), 0);
      }
      if (clearNormalForce) {
        std::fill(normalPrioForceApplied.begin(), normalPrioForceApplied.end(), false);
      }
      std::fill(prioPollTurns.begin(), prioPollTurns.end(), 0);
      std::fill(prioRefetchTicks.begin(), prioRefetchTicks.end(), 0);
    } else {
      size_t s = static_cast<size_t>(targetSlot);
      if (s < actualAudioBasePriorities.size())
        actualAudioBasePriorities[s] = 0;
      if (clearRelative && s < actualThreadRelativePrios.size())
        actualThreadRelativePrios[s] = 0;
      if (clearNormalForce && s < normalPrioForceApplied.size())
        normalPrioForceApplied[s] = false;
      if (s < prioPollTurns.size())
        prioPollTurns[s] = 0;
      if (s < prioRefetchTicks.size())
        prioRefetchTicks[s] = 0;
    }
  }

  void StoreSlotDynamicPriority(size_t slot, int actualDynPri, int curRel) {
    if (actualAudioBasePriorities.size() <= slot)
      actualAudioBasePriorities.resize(slot + 1, 0);
    if (actualThreadRelativePrios.size() <= slot)
      actualThreadRelativePrios.resize(slot + 1, 0);
    actualAudioBasePriorities[slot] = actualDynPri;
    actualThreadRelativePrios[slot] = curRel;
  }

  int ResolveFallbackBasePriority(int threadPrio) const {
    if (IsFixedThreadPriority(threadPrio))
      return DecodeFixedThreadPriority(threadPrio);
    DWORD effClass = (processPriorityClass != 0) ? processPriorityClass
                                                 : NORMAL_PRIORITY_CLASS;
    int rank = FindRankByPrio(effClass, threadPrio);
    const auto *entry = GetMatrixEntryByRank(rank);
    return entry ? entry->basePriority : (threadPrio + 8);
  }
};

// 全体設定
struct GlobalConfig {
  int defaultAudioCore; // デフォルト隔離コア (代表コア #0 始まり)
  DWORD_PTR defaultAudioAffinityMask; // デフォルト隔離オーディオコアマスク (0:
                                      // defaultAudioCoreから単一生成)
  DWORD_PTR normalAffinityMask; // 通常スレッド退避先マスク (0:
                                // 隔離コア以外の全コア自動)
  int pollingIntervalMs;        // 監視周期 (デフォルト 500ms)
  double defaultCyclesDelta =
      5.0; // 32KBスタック走査を発行する秒換算負荷閾値 (M/s, デフォルト 5.0)
  std::string rawDefaultCyclesDeltaStr =
      ""; // INIの生文字列 (空欄状態の保持・再出力用)
  std::vector<int>
      columnWidths; // 各カラム幅 (論理ピクセル, 空の場合はデフォルト)
  int windowHeight =
      0; // ウィンドウ全体の高さ (論理ピクセル, 0 の場合は自動計算)
  int unlistedMaskMode = 0;
  std::vector<std::string> unlistedExclusions;
  std::vector<ProcessRule> rules; // 監視プロセス一覧
};

class ThreadIsolator {
public:
  ThreadIsolator();
  ~ThreadIsolator();

  void Initialize(const GlobalConfig &config);
  void UpdateConfig(const GlobalConfig &config);
  GlobalConfig GetConfig();

  // 500ms タイマーごとにメインループから呼び出される走査・隔離関数
  bool ScanAndIsolate();

  // ルール管理
  void AddRule(const ProcessRule &rule);
  void RemoveRule(size_t index);
  void UpdateRule(size_t index, const ProcessRule &rule);
  void ToggleProcessBypass(size_t index, size_t slot = 0);
  void RestartSearch(size_t index);
  void ResumeMultiSearch(size_t index);
  bool ToggleSuspendAudioThread(size_t index, DWORD tid = 0);
  bool IsAudioThreadSuspended(size_t index, DWORD tid) const;
  void ResumeAllSuspendedThreads(bool restoreAudioDg = true);
  std::vector<ProcessRule> GetRulesSnapshot();
  void SortRulesByName();

  // ポーリング間隔の正規化 (100, 200, 500, 1000 ms のみに限定)
  static int NormalizePollingInterval(int ms);

  // システム情報ヘルパー
  static int GetSystemCoreCount();
  static DWORD_PTR GetFullCoreMask(int coreCount);
  static DWORD_PTR MakeCoreMask(int coreIndex);
  static DWORD_PTR MakeDefaultNormalMask(int coreCount, int isolatedCore);

  // Chromium Audio Service モード: プロセスのコマンドラインを取得
  static std::string QueryProcessCommandLine(HANDLE hProcess);
  // Chromium判定: exe ファイルから "chromeos" 文字列を検索
  static bool DetectChromiumExe(HANDLE hProcess);

private:
  mutable std::mutex m_mutex;
  GlobalConfig m_config;

  // ── リファクタリング: 共通ヘルパーメソッド ──
  // Chromium 系 PID 追跡状態の一括クリア
  void ClearChromiumTrackingState(DWORD pid);
  // AppType: 0 終了・削除・Bypass 時の標準状態復元
  // audiodg.exe: 全コア 0xFFF / Normal / Boost有効 / 全TID +2
  // lsass.exe (isLsass=true): 全コア 0xFFF / 記録済み元優先度クラス / Boost有効 / 変更済みTIDを記録済み元優先度へ
  void RestoreAudioDgProcessLocked(DWORD targetPid = 0, bool isLsass = false);
  // AppType: 0 適用済み PID が指定種別 (audiodg / lsass) に存在するか
  bool HasType0AppliedPidsLocked(bool isLsass) const;
  // lsass.exe: TID の元スレッド優先度を初回変更前に 1 回だけ記録
  void RecordLsassOrigThreadPrioLocked(DWORD pid, DWORD tid);
  // Suspend 中オーディオスレッドの安全な Resume
  static void ResumeAudioThreadIfSuspended(ProcessRule &rule);
  // 表示用スレッドカウントの算出・更新 (戻り値: stateChanged)
  static bool UpdateDisplayThreadCount(ProcessRule &rule, int totalThreadCount);
  // ルール状態変更ログ出力
  static void LogRuleStateChange(const ProcessRule &rule);
  // 定常状態 (AppType 0, 2 以外) の 3 秒周期監視ゲート判定・即時起床ヘルパー
  bool IsRuleInSteadyState(const ProcessRule &rule) const;
  static void WakeUpSteadyRule(ProcessRule &rule, int graceTurns = 2);
  static void ResetDynamicPriorityFetch(ProcessRule &rule, int targetSlot = -1);
  static bool ShouldFetchDynamicPriority(ProcessRule &rule, size_t slot);

  // オーディオスレッドへの優先度・Ideal
  // Processor・アフィニティマスク適用共通ルーチン (Type 1〜5 共通)
  bool ApplyAudioThreadSettings(HANDLE hThread, DWORD tid, int targetAudioPrio,
                                int audioCore, DWORD_PTR audioMask,
                                ProcessRule &rule,
                                DWORD_PTR knownAffinity = 0);

  // 通常スレッドへのアフィニティマスク退避・Ideal Processor 分散適用共通ルーチン (Type 1〜5
  // 共通)
  bool EvacuateNormalThreadSettings(HANDLE hThread, DWORD tid,
                                    DWORD_PTR normalMask,
                                    int idealCore = -1,
                                    DWORD_PTR knownAffinity = 0);

  // スロット別ワンショット優先度リセット + オーディオスレッド設定適用 + 2段階 Dyn Pri 取得共通ルーチン (DRY-3)
  bool ProcessSlotPriorityAndDynPri(HANDLE hThread, DWORD tid, size_t slotIdx,
                                    int assignedCore, DWORD_PTR assignedMask,
                                    ProcessRule &rule, DWORD_PTR knownAff = 0,
                                    int *pPrimaryAudioPrio = nullptr);

  // ScanAndIsolate フェーズ分割ヘルパー (KISS-1)
  void ResetStoppedOrBypassedRuleState(ProcessRule &rule, bool isBypassed);
  void IsolateAudioDgRule(
      ProcessRule &rule, const std::vector<DWORD> &pids,
      const std::unordered_map<DWORD, std::vector<THREADENTRY32>> &processThreads,
      DWORD_PTR audioMask, bool &stateChanged);
  void IsolateChromiumRule(
      ProcessRule &rule, const std::vector<DWORD> &pids,
      const std::unordered_set<DWORD> &allActivePids,
      std::unordered_map<DWORD, std::vector<THREADENTRY32>> &processThreads,
      std::unordered_map<DWORD, std::unordered_map<DWORD, DWORD_PTR>>
          &processThreadAffinities,
      bool shouldScanProcesses, int coreCount, DWORD_PTR audioMask,
      DWORD_PTR normalMask, DWORD_PTR parentMask, bool &stateChanged);
  void IsolateStandardOrMultiSlotRule(
      ProcessRule &rule, const std::vector<DWORD> &pids,
      const std::unordered_set<DWORD> &allActivePids,
      const std::unordered_map<DWORD, std::vector<THREADENTRY32>> &processThreads,
      const std::unordered_map<DWORD, std::unordered_map<DWORD, DWORD_PTR>>
          &processThreadAffinities,
      int coreCount, int intervalMs, int turnsPerSec, DWORD_PTR audioMask,
      DWORD_PTR baseNormal, DWORD_PTR normalMask, DWORD_PTR parentMask,
      bool &stateChanged);

  // キー: TID, 値: 適用済みマスク
  std::unordered_map<DWORD, DWORD_PTR> m_appliedThreads;
  // キー: TID, 値: 適用済み Ideal Processor 番号
  std::unordered_map<DWORD, int> m_appliedIdealCores;
  size_t m_idealRoundRobinCounter = 0;

  // Chromium モード: アフィニティ適用済み子プロセス PID セット (差分検出用)
  std::unordered_set<DWORD> m_chromiumMaskedPids;

  // 非Chromium: 親プロセスマスク拡張済み PID セット
  // (差分検出・定常時API呼び出し削減用)
  std::unordered_set<DWORD> m_nonChromiumMaskedPids;

  // 全種別共通: HighQoS 初回適用済み PID セット (新規検出PIDに1回のみ発行)
  std::unordered_set<DWORD> m_highQosAppliedPids;

  // Chromium Audio Service スレッド追従管理 (テスト仕様: 蓄積保持)
  struct ChromiumThreadTrackInfo {
    uint8_t flag = 0; // 0: 未検査, 1: 非オーディオ, 2: オーディオ (確定)
    ULONG64 lastCycles = 0;
    ULONG64 lastDelta = 0;
  };
  struct ThreadSamplingEntry {
    DWORD tid = 0;
    int64_t deltas[4] = {0}; // Δ(0) ... Δ(3)。脱落時は deltas[0] = -1
    ULONG64 lastCycle = 0;
  };
  struct ChromiumAudioState {
    int step = 1; // 1: 初期ベースライン, 2: 待機ループ, 3: サンプリング中
    int k = 0;    // サンプリングインデックス (1..3)
    std::vector<ThreadSamplingEntry> d; // d(n)
    bool samplingActive = false; // Step 3 サンプリング中 (タイマー加速制御用)
    bool initialEvaluated = false;
  };
  std::unordered_map<DWORD, std::unordered_map<DWORD, ChromiumThreadTrackInfo>>
      m_chromiumThreadTracks;
  std::unordered_map<DWORD, ChromiumAudioState> m_chromiumAudioStates;

  // audiodg.exe (AppType: 0) 適用済み TID セットおよび前回適用優先度 (キー: PID)
  std::unordered_map<DWORD, std::unordered_set<DWORD>> m_audioDgAppliedTids;
  std::unordered_map<DWORD, int> m_audioDgLastPrio;
  // lsass.exe (AppType: 0) 適用済み PID セット、元プロセス優先度クラス、元スレッド優先度 (キー: PID)
  std::unordered_set<DWORD> m_lsassType0Pids;
  std::unordered_map<DWORD, DWORD> m_lsassOrigPrioClass;
  std::unordered_map<DWORD, std::unordered_map<DWORD, int>> m_lsassOrigThreadPrio;

  // 永続オーディオスレッドトラッキング (キー: PID, 値: (キー: TID, 値:
  // スレッド表示名))
  std::unordered_map<DWORD, std::unordered_map<DWORD, std::string>>
      m_trackedAudioThreads;

  struct ProcessSamplingState {
    std::unordered_map<DWORD, ULONG64> lastCycles; // サイクルタイム前回計測値
    std::unordered_map<DWORD, ULONGLONG> latestDelta; // 直近ターンの瞬間デルタ
    std::unordered_set<DWORD>
        audioCandidateTids; // オーディオ関連と判定された候補 TID
    std::unordered_set<DWORD>
        timeCriticalTids; // AppType 3 (DAW) 初回 Time Critical 救済フラグ TID
    std::unordered_set<DWORD>
        socketCandidateTids; // ソケット送受信候補 TID (mswsock.dll / ws2_32.dll)
    std::unordered_set<DWORD>
        vmGuiTids; // Voicemeeter GUI スレッド TID (user32/gdi32/gdiplus/win32u)
    std::unordered_set<DWORD> inspectedTids; // スタック検査済み TID (生涯1回)
  };
  std::unordered_map<DWORD, ProcessSamplingState> m_samplingStates;

  // ── スレッド走査基本情報 ──
  struct LocalThreadInfo {
    DWORD tid;
    LONG basePri;
    int priority;
    HANDLE hThread;
    DWORD_PTR currentAffinity;
  };

  // スレッド探索・確定共通ルーチン (Searching... / Standby 3..1)
  bool TryIdentifyAudioThread(ProcessRule &rule, ProcessSamplingState &sampleState,
                              const std::vector<LocalThreadInfo> &threadInfos,
                              HANDLE hProcess, DWORD pid, DWORD_PTR audioMask,
                              int intervalMs, const char *phaseName,
                              DWORD &identifiedAudioTid,
                              std::string &identifiedAudioLabel,
                              bool &stateChanged);

  // スレッドスナップショット遅延用キャッシュ (キー: PID)
  std::unordered_map<DWORD, std::vector<DWORD>> m_cachedProcessTids;
  std::unordered_map<DWORD, int> m_lastProcessThreadCount;
  DWORD_PTR m_activeUnlistedMask = 0;
  std::unordered_set<DWORD> m_unlistedMaskedPids;
  DWORD m_unlistedApplyCount = 0;
  bool m_hasUnlistedMaskInOs = false;
  bool m_debugPrivilegeEnabled = false;
  bool m_forceProcessSnapshot = false;
  bool m_suppressAudioDgRestore = false;
  void EnableDebugPrivilegeOnce();
  std::unordered_set<std::string> BuildUnlistedWhitelist(bool includeExclusions = true) const;
  void RestoreAffinityForProcessNamesLocked(const std::unordered_set<std::string> &namesLower);
  bool ApplyUnlistedMaskLocked(int mode, DWORD_PTR targetMask);

public:
  // Unlisted プロセス強制アフィニティ制御
  bool ApplyUnlistedMask(int mode, DWORD_PTR targetMask);
  void StopUnlistedPollingMask();
  bool ReleaseUnlistedMask();
  bool HasAppliedUnlistedMask() const;
  void UpdateUnlistedExclusions(const std::vector<std::string> &exclusions);
  DWORD GetUnlistedApplyCount() const;
  static bool IsAudioDgProcess(const std::string &name);
  static bool IsLsassProcess(const std::string &name);
  // AppType: 0 (PID 単位制御) 対象: audiodg.exe / lsass.exe
  static bool IsType0Process(const std::string &name);
  static bool IsRoonApplianceProcess(const std::string &name);
  static bool IsRaatServerProcess(const std::string &name);
  static bool IsRoonBridgeProcess(const std::string &name);
  static bool IsVoicemeeterProcess(const std::string &name);
  static void NormalizeSpecialRule(ProcessRule &rule);
  static size_t GetRuleSlotCount(const ProcessRule &rule);
  static bool IsMultiSlotRule(const ProcessRule &rule);
  // 動的タイマー要求周期 (ms) を取得
  UINT GetDesiredPollingIntervalMs() const;
};

} // namespace ati
