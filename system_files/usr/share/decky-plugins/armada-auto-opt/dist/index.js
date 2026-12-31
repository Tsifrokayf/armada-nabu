const manifest = { name: "Armada Auto-Optimizer" };
const API_VERSION = 2;
const internalAPIConnection = window.__DECKY_SECRET_INTERNALS_DO_NOT_USE_OR_YOU_WILL_BE_FIRED_deckyLoaderAPIInit;

if (!internalAPIConnection) {
    throw new Error("[@decky/api]: Decky Loader API was not initialized.");
}

let api;
try {
    api = internalAPIConnection.connect(API_VERSION, manifest.name);
} catch {
    api = internalAPIConnection.connect(1, manifest.name);
}

const callBackend = api.call;
const definePlugin = (fn) => (...args) => fn(...args);

function detectIsRu() {
    try {
        const candidates = [];
        const lm = window.LocalizationManager;
        if (lm) {
            if (Array.isArray(lm.m_rgLocalesToUse) && lm.m_rgLocalesToUse.length) {
                candidates.push(lm.m_rgLocalesToUse[0]);
            }
            if (typeof lm.GetPreferredLocales === "function") {
                const pref = lm.GetPreferredLocales();
                if (Array.isArray(pref) && pref.length) candidates.push(pref[0]);
            }
        }
        if (document?.documentElement?.lang) candidates.push(document.documentElement.lang);
        if (navigator?.language) candidates.push(navigator.language);
        if (Array.isArray(navigator?.languages) && navigator.languages.length) {
            candidates.push(navigator.languages[0]);
        }
        for (const raw of candidates) {
            const s = String(raw || "").trim().toLowerCase();
            if (!s) continue;
            return s === "russian" || s.startsWith("ru");
        }
    } catch {}
    return false;
}

const STRINGS_RU = {
    title: "Автооптимизатор игр",
    hwNoNpu: "без Vela NPU",
    hwHasNpu: "Vela NPU",
    secLive: "Телеметрия в игре",
    lblGameGpu: "GPU игры",
    lblGsGpu: "GPU Gamescope",
    lblBigCpu: "Big+Prime CPU",
    lblLayers: "Слои / Протон",
    layerClean: "Чисто",
    layerVela: "Vela GPU!",
    layerMh: "2× MangoHud",
    secActiveGame: "Настройка игры",
    runningTag: "ЗАПУЩЕНА",
    conflictsNone: "Конфликтов нет · оптимально",
    conflictsFound: (n) => `Найдено проблем: ${n}`,
    lblProfile: "Профиль",
    lblRes: "Разрешение",
    modes: {
        auto: "Авто",
        performance: "Макс FPS",
        balanced: "Баланс",
        quality: "Качество",
        compatible: "Совмест.",
        off: "Выкл",
    },
    resAuto: "Авто",
    btnApply: "Применить",
    btnApplying: "Применение...",
    btnRestore: "Сброс",
    secLibrary: "Установленные игры",
    btnOptAll: "Оптимизировать все игры",
    btnRescan: "Обновить",
    noGames: "Установленные игры Steam не найдены.",
    okBadge: "OK",
    secRules: "Автоправила при запуске",
    tAutoLaunch: "Автооптимизация при запуске",
    tAutoLaunchDesc: "Автоматически подбирает DXVK/VKD3D, FEX и очищает тяжёлые слои перед стартом любой игры Steam",
    tBlockVela: "Блокировать Vela GPU без NPU",
    tBlockVelaDesc: "Отключает GPU-фоллбэк Vela (SGSR3/Enhance) на чипах без NPU (на Adreno 640 это +100..180% FPS)",
    tBlockAparejo: "Убирать дубль MangoHud",
    tBlockAparejoDesc: "Блокирует второй слой libMangoHud.so от Aparejo поверх системного mangoapp",
    tLinearGs: "Линейный 32×4 скейлинг Gamescope",
    tLinearGsDesc: "Использует оптимизированный скейлер вместо тяжёлого двойного FSR в композиторе",
    tSyncProton: "Автовыбор лучшего Proton",
    tSyncProtonDesc: "На Adreno 640 автоматически ставит Proton 11 (DXVK 2.7.1 быстрее Sarek в 2.5×)",
    appliedToast: (n) => `Применено (${n})`,
    allDoneToast: (n) => `Оптимизировано игр: ${n}`,
    restoredToast: "Настройки сброшены",
    unitMhz: "МГц",
    unitGb: "ГБ",
};

const STRINGS_EN = {
    title: "Game Auto-Optimizer",
    hwNoNpu: "no Vela NPU",
    hwHasNpu: "Vela NPU",
    secLive: "Live Bottleneck Telemetry",
    lblGameGpu: "Game GPU",
    lblGsGpu: "Gamescope GPU",
    lblBigCpu: "Big+Prime CPU",
    lblLayers: "Layers / Proton",
    layerClean: "Clean",
    layerVela: "Vela GPU!",
    layerMh: "2x MangoHud",
    secActiveGame: "Game Tuning",
    runningTag: "RUNNING",
    conflictsNone: "No conflicts · optimal",
    conflictsFound: (n) => `${n} bottleneck(s) found`,
    lblProfile: "Profile",
    lblRes: "Resolution",
    modes: {
        auto: "Auto",
        performance: "Max FPS",
        balanced: "Balanced",
        quality: "Quality",
        compatible: "Compat",
        off: "Off",
    },
    resAuto: "Auto",
    btnApply: "Apply",
    btnApplying: "Applying...",
    btnRestore: "Restore",
    secLibrary: "Installed Games",
    btnOptAll: "Optimize All Games",
    btnRescan: "Scan",
    noGames: "No installed Steam games found.",
    okBadge: "OK",
    secRules: "Automatic Launch Rules",
    tAutoLaunch: "Auto-Optimize on Launch",
    tAutoLaunchDesc: "Automatically applies optimal DXVK/VKD3D, FEX, and clean layers before every Steam game launch",
    tBlockVela: "Block Vela GPU without NPU",
    tBlockVelaDesc: "Disables Vela SGSR3/Enhance GPU fallback on SoCs without NPU (+100..180% FPS on Adreno 640)",
    tBlockAparejo: "Block Duplicate MangoHud",
    tBlockAparejoDesc: "Prevents Aparejo from stacking a second libMangoHud.so layer over Gamescope mangoapp",
    tLinearGs: "Gamescope 32x4 Linear Scaler",
    tLinearGsDesc: "Uses the coalesced Adreno 640 Linear fast path instead of heavy double-upscale FSR",
    tSyncProton: "Auto-Select Best Proton",
    tSyncProtonDesc: "Picks Proton 11 (DXVK 2.7.1, 2.5x lower GPU load than Sarek) on Adreno 640 automatically",
    appliedToast: (n) => `Applied (${n})`,
    allDoneToast: (n) => `Optimized ${n} game(s)`,
    restoredToast: "Settings restored",
    unitMhz: "MHz",
    unitGb: "GB",
};

function getStrings() {
    return detectIsRu() ? STRINGS_RU : STRINGS_EN;
}

function getRunningGame() {
    try {
        const running = DFL.Router?.MainRunningApp ?? window.Router?.MainRunningApp;
        if (!running?.appid) return null;
        return {
            appid: String(running.appid),
            name: running.display_name || running.displayName || `App ${running.appid}`,
        };
    } catch {
        return null;
    }
}

const h = SP_REACT.createElement;

function OptimizerTitle() {
    const T = getStrings();
    return h("div", { style: { fontWeight: 600 } }, T.title);
}

function MetricTile({ label, primary, secondary, accent }) {
    return h(
        "div",
        {
            style: {
                background: "rgba(255,255,255,0.05)",
                border: "1px solid rgba(255,255,255,0.08)",
                borderRadius: "8px",
                padding: "7px 9px",
                display: "flex",
                flexDirection: "column",
                gap: "2px",
                minWidth: 0,
            },
        },
        h("div", { style: { fontSize: "10.5px", color: "#94a3b8" } }, label),
        h(
            "div",
            {
                style: {
                    fontSize: "13.5px",
                    fontWeight: 600,
                    color: accent || "#f8fafc",
                    fontVariantNumeric: "tabular-nums",
                    whiteSpace: "nowrap",
                    overflow: "hidden",
                    textOverflow: "ellipsis",
                },
            },
            primary
        ),
        h(
            "div",
            {
                style: {
                    fontSize: "10.5px",
                    color: "#cbd5e1",
                    fontVariantNumeric: "tabular-nums",
                    whiteSpace: "nowrap",
                    overflow: "hidden",
                    textOverflow: "ellipsis",
                },
            },
            secondary
        )
    );
}

function AutoOptPanel() {
    const isRu = detectIsRu();
    const T = isRu ? STRINGS_RU : STRINGS_EN;

    const [state, setState] = SP_REACT.useState(null);
    const [live, setLive] = SP_REACT.useState(null);
    const [selectedAppid, setSelectedAppid] = SP_REACT.useState("");
    const [draftMode, setDraftMode] = SP_REACT.useState("auto");
    const [draftRes, setDraftRes] = SP_REACT.useState("auto");
    const [busy, setBusy] = SP_REACT.useState(false);
    const [notice, setNotice] = SP_REACT.useState("");

    const running = getRunningGame();

    const syncSelectionFromState = SP_REACT.useCallback((st, preferId) => {
        if (!st?.games?.length) return;
        const targetId =
            preferId ||
            (getRunningGame()?.appid || "") ||
            st.games[0].analysis.appid;
        const found = st.games.find((g) => g.analysis.appid === targetId) || st.games[0];
        setSelectedAppid(found.analysis.appid);
        setDraftMode(found.user_mode || "auto");
        setDraftRes(found.user_resolution || "auto");
    }, []);

    const loadState = SP_REACT.useCallback(async (forceScan = false) => {
        setBusy(true);
        try {
            const st = await callBackend("get_state", Boolean(forceScan));
            if (st) {
                setState(st);
                syncSelectionFromState(st, selectedAppid);
            }
        } catch {}
        finally {
            setBusy(false);
        }
    }, [selectedAppid, syncSelectionFromState]);

    SP_REACT.useEffect(() => {
        loadState(false);
    }, []);

    SP_REACT.useEffect(() => {
        let cancelled = false;
        const pollLive = async () => {
            try {
                const sample = await callBackend("get_live_telemetry");
                if (!cancelled) setLive(sample || null);
            } catch {}
        };
        pollLive();
        const id = window.setInterval(pollLive, 2600);
        return () => {
            cancelled = true;
            window.clearInterval(id);
        };
    }, []);

    const flashNotice = (msg) => {
        setNotice(msg);
        window.setTimeout(() => setNotice((prev) => (prev === msg ? "" : prev)), 3200);
    };

    const onSelectGame = (item) => {
        setSelectedAppid(item.analysis.appid);
        setDraftMode(item.user_mode || "auto");
        setDraftRes(item.user_resolution || "auto");
    };

    const onApplyGame = async (appid, mode, res) => {
        setBusy(true);
        try {
            const st = await callBackend("apply_game", String(appid), String(mode), String(res), true);
            if (st) {
                setState(st);
                const acts = st.last_result?.actions?.length || 1;
                flashNotice(T.appliedToast(acts));
            }
        } finally {
            setBusy(false);
        }
    };

    const onRestoreGame = async (appid) => {
        setBusy(true);
        try {
            const st = await callBackend("restore_game", String(appid));
            if (st) {
                setState(st);
                setDraftMode("auto");
                setDraftRes("auto");
                flashNotice(T.restoredToast);
            }
        } finally {
            setBusy(false);
        }
    };

    const onApplyAll = async () => {
        setBusy(true);
        try {
            const st = await callBackend("apply_all");
            if (st) {
                setState(st);
                flashNotice(T.allDoneToast(st.last_result?.count ?? st.games?.length ?? 0));
            }
        } finally {
            setBusy(false);
        }
    };

    const onToggleRule = async (key, val) => {
        setBusy(true);
        try {
            const st = await callBackend("update_global_config", { [key]: Boolean(val) });
            if (st) setState(st);
        } finally {
            setBusy(false);
        }
    };

    const hw = state?.hardware || {};
    const cfg = state?.config || {};
    const games = state?.games || [];
    const activeItem =
        games.find((g) => g.analysis.appid === selectedAppid) ||
        (running ? games.find((g) => g.analysis.appid === running.appid) : null) ||
        games[0] ||
        null;

    const modeKeys = ["auto", "performance", "balanced", "quality", "compatible", "off"];
    const resChoices = ["auto", "1280x800", "1440x900", "1600x1000", "1920x1200"];

    const liveDot =
        live?.bottleneck === "vela_conflict"
            ? "#f87171"
            : live?.bottleneck === "balanced"
            ? "#34d399"
            : "#fbbf24";

    const layerStatus = live?.vela_active
        ? T.layerVela
        : live?.mangohud_layer
        ? T.layerMh
        : T.layerClean;
    const layerAccent = live?.vela_active ? "#f87171" : live?.mangohud_layer ? "#fbbf24" : "#34d399";

    return h(
        "div",
        { style: { display: "flex", flexDirection: "column", gap: "4px" } },

        /* Hardware capability bar + flash notice */
        h(
            DFL.PanelSection,
            null,
            h(
                DFL.PanelSectionRow,
                null,
                h(
                    "div",
                    {
                        style: {
                            padding: "7px 10px",
                            borderRadius: "8px",
                            background: "rgba(255,255,255,0.06)",
                            border: "1px solid rgba(255,255,255,0.08)",
                            display: "flex",
                            flexDirection: "column",
                            gap: "3px",
                        },
                    },
                    h(
                        "div",
                        { style: { fontSize: "12px", fontWeight: 600, color: "#f8fafc" } },
                        `${hw.soc || "SM8150"} · ${hw.gpu || "Adreno 640"} · ${hw.has_vela_npu ? T.hwHasNpu : T.hwNoNpu}`
                    ),
                    h(
                        "div",
                        { style: { fontSize: "11px", color: "#94a3b8" } },
                        `${Object.keys(hw.protons || {}).join(" / ") || "Proton"} · ${Math.round((hw.ram_mb || 6144) / 1024)} GB RAM`
                    ),
                    notice
                        ? h(
                              "div",
                              {
                                  style: {
                                      marginTop: "3px",
                                      fontSize: "11px",
                                      fontWeight: 600,
                                      color: "#34d399",
                                  },
                              },
                              notice
                          )
                        : null
                )
            )
        ),

        /* Live Bottleneck Telemetry (shown whenever a game is running) */
        live?.running
            ? h(
                  DFL.PanelSection,
                  { title: T.secLive },
                  h(
                      DFL.PanelSectionRow,
                      null,
                      h(
                          "div",
                          {
                              style: {
                                  display: "flex",
                                  alignItems: "flex-start",
                                  gap: "8px",
                                  padding: "7px 10px",
                                  borderRadius: "8px",
                                  background: "rgba(255,255,255,0.05)",
                                  marginBottom: "6px",
                              },
                          },
                          h("span", {
                              style: {
                                  width: "9px",
                                  height: "9px",
                                  marginTop: "4px",
                                  borderRadius: "50%",
                                  background: liveDot,
                                  boxShadow: `0 0 8px ${liveDot}`,
                                  flexShrink: 0,
                              },
                          }),
                          h(
                              "div",
                              { style: { fontSize: "11.5px", color: "#e2e8f0", lineHeight: 1.35 } },
                              isRu ? live.diagnosis_ru : live.diagnosis_en
                          )
                      )
                  ),
                  h(
                      DFL.PanelSectionRow,
                      null,
                      h(
                          "div",
                          { style: { display: "grid", gridTemplateColumns: "1fr 1fr", gap: "6px" } },
                          h(MetricTile, {
                              label: T.lblGameGpu,
                              primary: `${live.game_gpu_pct}%`,
                              secondary: `${live.gpu_mhz || "—"} ${T.unitMhz} · ${live.comm}`,
                              accent: live.total_gpu_pct >= 90 ? "#fbbf24" : "#f8fafc",
                          }),
                          h(MetricTile, {
                              label: T.lblGsGpu,
                              primary: `${live.gs_gpu_pct}%`,
                              secondary: `Total ${live.total_gpu_pct}%`,
                              accent: live.gs_gpu_pct > 30 ? "#fbbf24" : "#34d399",
                          }),
                          h(MetricTile, {
                              label: T.lblBigCpu,
                              primary: `${live.big_cpu_pct}%`,
                              secondary: "Kryo 485 (cpu4–7)",
                              accent: live.big_cpu_pct >= 82 ? "#fbbf24" : "#f8fafc",
                          }),
                          h(MetricTile, {
                              label: T.lblLayers,
                              primary: layerStatus,
                              secondary: live.vela_active ? "SGSR3 GPU" : "UBWC OK",
                              accent: layerAccent,
                          })
                      )
                  )
              )
            : null,

        /* Selected / Active Game Tuning Card */
        activeItem
            ? h(
                  DFL.PanelSection,
                  { title: T.secActiveGame },
                  h(
                      DFL.PanelSectionRow,
                      null,
                      h(
                          "div",
                          {
                              style: {
                                  background: "rgba(255,255,255,0.05)",
                                  border: "1px solid rgba(255,255,255,0.09)",
                                  borderRadius: "8px",
                                  padding: "9px 10px",
                                  display: "flex",
                                  flexDirection: "column",
                                  gap: "6px",
                              },
                          },
                          h(
                              "div",
                              { style: { display: "flex", alignItems: "center", justifyContent: "space-between", gap: "6px" } },
                              h(
                                  "div",
                                  {
                                      style: {
                                          fontSize: "13px",
                                          fontWeight: 700,
                                          color: "#f8fafc",
                                          overflow: "hidden",
                                          textOverflow: "ellipsis",
                                          whiteSpace: "nowrap",
                                      },
                                  },
                                  activeItem.analysis.name
                              ),
                              running?.appid === activeItem.analysis.appid
                                  ? h(
                                        "span",
                                        {
                                            style: {
                                                fontSize: "9.5px",
                                                fontWeight: 700,
                                                padding: "2px 6px",
                                                borderRadius: "4px",
                                                background: "rgba(52,211,153,0.18)",
                                                color: "#34d399",
                                                flexShrink: 0,
                                            },
                                        },
                                        T.runningTag
                                    )
                                  : null
                          ),
                          h(
                              "div",
                              { style: { fontSize: "11px", color: "#94a3b8" } },
                              `${activeItem.analysis.engine} · ${String(activeItem.analysis.api || "").toUpperCase()} · ${activeItem.analysis.arch} · ${activeItem.analysis.size_gb} ${T.unitGb}`
                          ),
                          activeItem.analysis.conflicts?.length
                              ? h(
                                    "div",
                                    { style: { display: "flex", flexDirection: "column", gap: "4px" } },
                                    activeItem.analysis.conflicts.map((c) =>
                                        h(
                                            "div",
                                            {
                                                key: c.id,
                                                style: {
                                                    fontSize: "11px",
                                                    lineHeight: 1.3,
                                                    padding: "5px 7px",
                                                    borderRadius: "6px",
                                                    background:
                                                        c.severity === "critical"
                                                            ? "rgba(248,113,113,0.16)"
                                                            : "rgba(251,191,36,0.14)",
                                                    color: c.severity === "critical" ? "#fca5a5" : "#fde68a",
                                                },
                                            },
                                            isRu ? c.ru : c.en
                                        )
                                    )
                                )
                              : h(
                                    "div",
                                    {
                                        style: {
                                            fontSize: "11px",
                                            fontWeight: 600,
                                            color: "#34d399",
                                        },
                                    },
                                    T.conflictsNone
                                ),
                          h(
                              "div",
                              {
                                  style: {
                                      fontSize: "11px",
                                      color: "#cbd5e1",
                                      paddingTop: "2px",
                                      borderTop: "1px solid rgba(255,255,255,0.08)",
                                  },
                              },
                              isRu ? activeItem.plan.summary_ru : activeItem.plan.summary_en
                          ),
                          (isRu ? activeItem.analysis.notes_ru : activeItem.analysis.notes_en)
                              ? h(
                                    "div",
                                    { style: { fontSize: "10.5px", color: "#94a3b8", lineHeight: 1.3 } },
                                    isRu ? activeItem.analysis.notes_ru : activeItem.analysis.notes_en
                                )
                              : null
                      )
                  ),

                  /* Profile selector */
                  h(
                      DFL.PanelSectionRow,
                      null,
                      h("div", { style: { fontSize: "11px", color: "#94a3b8", marginBottom: "4px" } }, T.lblProfile),
                      h(
                          "div",
                          { style: { display: "grid", gridTemplateColumns: "repeat(3, 1fr)", gap: "5px" } },
                          modeKeys.map((mk) => {
                              const active = draftMode === mk;
                              return h(
                                  DFL.DialogButton,
                                  {
                                      key: mk,
                                      disabled: busy,
                                      onClick: () => setDraftMode(mk),
                                      style: {
                                          minWidth: 0,
                                          padding: "6px 4px",
                                          fontSize: "11px",
                                          fontWeight: active ? 700 : 500,
                                          background: active ? "#1a9fff" : "rgba(255,255,255,0.08)",
                                          color: active ? "#0b1220" : "#e2e8f0",
                                      },
                                  },
                                  T.modes[mk]
                              );
                          })
                      )
                  ),

                  /* Resolution selector */
                  h(
                      DFL.PanelSectionRow,
                      null,
                      h("div", { style: { fontSize: "11px", color: "#94a3b8", marginBottom: "4px" } }, T.lblRes),
                      h(
                          "div",
                          { style: { display: "grid", gridTemplateColumns: "repeat(3, 1fr)", gap: "5px" } },
                          resChoices.map((rc) => {
                              const active = draftRes === rc;
                              return h(
                                  DFL.DialogButton,
                                  {
                                      key: rc,
                                      disabled: busy,
                                      onClick: () => setDraftRes(rc),
                                      style: {
                                          minWidth: 0,
                                          padding: "5px 3px",
                                          fontSize: "10.5px",
                                          fontWeight: active ? 700 : 500,
                                          background: active ? "#38bdf8" : "rgba(255,255,255,0.08)",
                                          color: active ? "#0b1220" : "#e2e8f0",
                                      },
                                  },
                                  rc === "auto" ? T.resAuto : rc.replace("x", "×")
                              );
                          })
                      )
                  ),

                  /* Apply / Restore buttons */
                  h(
                      DFL.PanelSectionRow,
                      null,
                      h(
                          "div",
                          { style: { display: "grid", gridTemplateColumns: "2fr 1fr", gap: "6px", marginTop: "2px" } },
                          h(
                              DFL.DialogButton,
                              {
                                  disabled: busy,
                                  onClick: () => onApplyGame(activeItem.analysis.appid, draftMode, draftRes),
                                  style: {
                                      minWidth: 0,
                                      padding: "8px 6px",
                                      fontSize: "12px",
                                      fontWeight: 700,
                                      background: "#22c55e",
                                      color: "#052e16",
                                  },
                              },
                              busy ? T.btnApplying : T.btnApply
                          ),
                          h(
                              DFL.DialogButton,
                              {
                                  disabled: busy,
                                  onClick: () => onRestoreGame(activeItem.analysis.appid),
                                  style: {
                                      minWidth: 0,
                                      padding: "8px 6px",
                                      fontSize: "12px",
                                      fontWeight: 600,
                                      background: "rgba(255,255,255,0.1)",
                                      color: "#e2e8f0",
                                  },
                              },
                              T.btnRestore
                          )
                      )
                  )
              )
            : null,

        /* Installed Games Library */
        h(
            DFL.PanelSection,
            { title: T.secLibrary },
            h(
                DFL.PanelSectionRow,
                null,
                h(
                    "div",
                    { style: { display: "grid", gridTemplateColumns: "2.3fr 1fr", gap: "6px", marginBottom: "6px" } },
                    h(
                        DFL.DialogButton,
                        {
                            disabled: busy || !games.length,
                            onClick: onApplyAll,
                            style: {
                                minWidth: 0,
                                padding: "8px 6px",
                                fontSize: "12px",
                                fontWeight: 700,
                                background: "#1a9fff",
                                color: "#0b1220",
                            },
                        },
                        T.btnOptAll
                    ),
                    h(
                        DFL.DialogButton,
                        {
                            disabled: busy,
                            onClick: () => loadState(true),
                            style: {
                                minWidth: 0,
                                padding: "8px 6px",
                                fontSize: "11.5px",
                                background: "rgba(255,255,255,0.09)",
                                color: "#e2e8f0",
                            },
                        },
                        T.btnRescan
                    )
                )
            ),
            games.length
                ? games.map((item) => {
                      const sel = activeItem && item.analysis.appid === activeItem.analysis.appid;
                      const cCount = item.analysis.conflicts?.length || 0;
                      return h(
                          DFL.PanelSectionRow,
                          { key: item.analysis.appid },
                          h(
                              DFL.DialogButton,
                              {
                                  onClick: () => onSelectGame(item),
                                  style: {
                                      width: "100%",
                                      textAlign: "left",
                                      padding: "7px 9px",
                                      background: sel ? "rgba(26,159,255,0.18)" : "rgba(255,255,255,0.05)",
                                      border: sel ? "1px solid rgba(56,189,248,0.6)" : "1px solid rgba(255,255,255,0.07)",
                                      borderRadius: "7px",
                                      color: "#f8fafc",
                                  },
                              },
                              h(
                                  "div",
                                  { style: { display: "flex", alignItems: "center", justifyContent: "space-between", gap: "6px" } },
                                  h(
                                      "div",
                                      { style: { minWidth: 0, flex: 1 } },
                                      h(
                                          "div",
                                          {
                                              style: {
                                                  fontSize: "12px",
                                                  fontWeight: 600,
                                                  overflow: "hidden",
                                                  textOverflow: "ellipsis",
                                                  whiteSpace: "nowrap",
                                              },
                                          },
                                          item.analysis.name
                                      ),
                                      h(
                                          "div",
                                          { style: { fontSize: "10.5px", color: "#94a3b8" } },
                                          `${String(item.analysis.api || "").toUpperCase()} · ${item.plan.resolution} · ${T.modes[item.user_mode] || item.user_mode}`
                                      )
                                  ),
                                  h(
                                      "span",
                                      {
                                          style: {
                                              fontSize: "10.5px",
                                              fontWeight: 700,
                                              padding: "2px 6px",
                                              borderRadius: "5px",
                                              background: cCount > 0 ? "rgba(248,113,113,0.22)" : "rgba(52,211,153,0.18)",
                                              color: cCount > 0 ? "#fca5a5" : "#34d399",
                                              flexShrink: 0,
                                          },
                                      },
                                      cCount > 0 ? `! ${cCount}` : T.okBadge
                                  )
                              )
                          )
                      );
                  })
                : h(
                      DFL.PanelSectionRow,
                      null,
                      h("div", { style: { fontSize: "12px", color: "#94a3b8" } }, T.noGames)
                  )
        ),

        /* Global Auto-Rules */
        h(
            DFL.PanelSection,
            { title: T.secRules },
            h(
                DFL.PanelSectionRow,
                null,
                h(DFL.ToggleField, {
                    label: T.tAutoLaunch,
                    description: T.tAutoLaunchDesc,
                    checked: Boolean(cfg.auto_on_launch ?? true),
                    disabled: busy,
                    onChange: (v) => onToggleRule("auto_on_launch", v),
                })
            ),
            h(
                DFL.PanelSectionRow,
                null,
                h(DFL.ToggleField, {
                    label: T.tBlockVela,
                    description: T.tBlockVelaDesc,
                    checked: Boolean(cfg.block_vela_without_npu ?? true),
                    disabled: busy,
                    onChange: (v) => onToggleRule("block_vela_without_npu", v),
                })
            ),
            h(
                DFL.PanelSectionRow,
                null,
                h(DFL.ToggleField, {
                    label: T.tBlockAparejo,
                    description: T.tBlockAparejoDesc,
                    checked: Boolean(cfg.block_aparejo_mangohud ?? true),
                    disabled: busy,
                    onChange: (v) => onToggleRule("block_aparejo_mangohud", v),
                })
            ),
            h(
                DFL.PanelSectionRow,
                null,
                h(DFL.ToggleField, {
                    label: T.tLinearGs,
                    description: T.tLinearGsDesc,
                    checked: Boolean(cfg.prefer_coalesced_linear ?? true),
                    disabled: busy,
                    onChange: (v) => onToggleRule("prefer_coalesced_linear", v),
                })
            ),
            h(
                DFL.PanelSectionRow,
                null,
                h(DFL.ToggleField, {
                    label: T.tSyncProton,
                    description: T.tSyncProtonDesc,
                    checked: Boolean(cfg.sync_steam_compat ?? true),
                    disabled: busy,
                    onChange: (v) => onToggleRule("sync_steam_compat", v),
                })
            )
        )
    );
}

const GaugeIcon = () =>
    h(
        "svg",
        {
            xmlns: "http://www.w3.org/2000/svg",
            width: "20",
            height: "20",
            viewBox: "0 0 24 24",
            fill: "none",
            stroke: "currentColor",
            strokeWidth: "2",
            strokeLinecap: "round",
            strokeLinejoin: "round",
        },
        h("path", { d: "M12 14l4-4" }),
        h("path", { d: "M3.34 19a10 10 0 1 1 17.32 0" }),
        h("circle", { cx: "12", cy: "14", r: "1.5" })
    );

const index = definePlugin(() => ({
    name: manifest.name,
    titleView: h(OptimizerTitle),
    content: h(AutoOptPanel),
    icon: h(GaugeIcon),
    onDismount() {},
}));

export { index as default };
