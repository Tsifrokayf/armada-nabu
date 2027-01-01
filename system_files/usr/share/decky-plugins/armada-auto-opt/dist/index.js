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

const DEFAULT_MANUAL = {
    compat_tool: "auto",
    fex_profile: "auto",
    cores: "big",
    gs_filter: -1,
    dxvk_float_emulation: "auto",
    present_mode: "auto",
    max_frame_latency: 0,
    compiler_threads: 0,
    dxvk_async: "auto",
    large_address_aware: "auto",
    turnip_cache_fix: true,
    steam_res_override: "auto",
    effects: {},
};

const STRINGS_RU = {
    title: "Автооптимизатор игр",
    hwNoNpu: "без Vela NPU",
    hwHasNpu: "Vela NPU",
    newGamesAutoOn: "Авто для новых игр: ВКЛ",
    newGamesAutoOff: "Авто для новых игр: ВЫКЛ",
    recentAuto: (name) => `Авто-оптимизирована новая игра: ${name}`,
    secLive: "Телеметрия в игре",
    lblGameGpu: "GPU игры",
    lblGsGpu: "GPU Gamescope",
    lblBigCpu: "Big+Prime CPU",
    lblLayers: "Слои / Протон",
    layerClean: "Чисто",
    layerVela: "Vela GPU!",
    layerMh: "2× MangoHud",
    secActiveGame: "Настройка выбранной игры",
    runningTag: "ЗАПУЩЕНА",
    conflictsNone: "Конфликтов нет · оптимально",
    lblProfile: "Профиль производительности",
    lblRes: "Разрешение рендера",
    modes: {
        auto: "Авто",
        performance: "Макс FPS",
        balanced: "Баланс",
        quality: "Качество",
        compatible: "Совмест.",
        off: "Выкл",
    },
    resAuto: "Авто",
    btnOptimizeThis: "Оптимизировать эту игру",
    btnApplying: "Применение...",
    btnRestore: "Сброс",
    btnOptShort: "Опт.",
    btnEffectsOpen: (n) => `Эффекты игры (${n})`,
    btnEffectsNone: "Эффекты игры (нет конфига)",
    btnAdvanced: "Расширенные ручные настройки",
    cfgFileLbl: "Конфиг:",
    cfgBackupBadge: "Бэкап .orig.bak",
    cfgAutoOpt: "Авто",
    cfgLivePrefix: "сейчас:",
    btnResetEffects: "Сброс",
    btnApplyDrawer: "Применить",
    advProton: "Proton / Рантайм",
    advFex: "Профиль FEX-Emu",
    advCores: "Ядра CPU",
    advCoresBig: "Big+Prime (4–7)",
    advCoresAll: "Все ядра (0–7)",
    advGsFilter: "Скейлер Gamescope",
    advGsAuto: "Авто",
    advGsLinear: "Linear 32×4",
    advGsNearest: "Nearest",
    advGsFsr: "FSR",
    advGsNis: "NIS",
    advFloat: "DXVK Float Emulation (DX9)",
    advPresent: "Vulkan Present Mode",
    advLatency: "Max Frame Latency",
    advThreads: "Потоки компиляции шейдеров",
    advAsync: "DXVK Async / Sarek",
    advLaa: "Large Address Aware (32-bit)",
    advSteamRes: "Принудит. разрешение Steam",
    advTurnipFix: "Turnip Cache-Coherent фикс",
    advOn: "Вкл",
    advOff: "Выкл",
    advAuto: "Авто",
    advResetManual: "Сброс",
    secLibrary: "Установленные игры",
    btnOptAll: "Оптимизировать все игры",
    btnRescan: "Обновить",
    noGames: "Установленные игры Steam не найдены.",
    okBadge: "OK",
    secRules: "Автоправила и новые игры",
    tAutoNew: "Автооптимизация новых игр",
    tAutoNewDesc: "Автоматически отслеживает свежеустановленные игры Steam и сам настраивает Proton, FEX, DXVK, разрешение и эффекты",
    tAutoLaunch: "Автооптимизация при запуске",
    tAutoLaunchDesc: "Подбирает DXVK/VKD3D, FEX и очищает тяжёлые слои перед каждым стартом игры (<25 мс)",
    tSyncRes: "Принудительное разрешение в Steam",
    tSyncResDesc: "Задаёт разрешение через Steam/Gamescope (работает даже для игр с бинарными конфигами, как FlatOut UC)",
    tBlockVela: "Блокировать Vela GPU без NPU",
    tBlockVelaDesc: "Отключает GPU-фоллбэк Vela (SGSR3/Enhance) на чипах без NPU (+100..180% FPS на Adreno 640)",
    tBlockAparejo: "Убирать дубль MangoHud",
    tBlockAparejoDesc: "Блокирует второй слой libMangoHud.so от Aparejo поверх системного mangoapp",
    tLinearGs: "Линейный 32×4 скейлинг Gamescope",
    tLinearGsDesc: "Использует оптимизированный скейлер вместо тяжёлого двойного FSR в композиторе",
    tSyncProton: "Автовыбор лучшего Proton",
    tSyncProtonDesc: "На Adreno 640 автоматически ставит Proton 11 (DXVK 2.7.1 быстрее Sarek в 2.5×)",
    appliedToast: (n) => `Оптимизировано (${n} действ.)`,
    appliedRunningToast: (n) => `Применено (${n}) · перезапустите игру для эффектов/разрешения`,
    btnRestartGame: "Перезапустить игру сейчас",
    restartingToast: "Перезапуск игры...",
    allDoneToast: (n) => `Оптимизировано игр: ${n}`,
    restoredToast: "Настройки и конфиг восстановлены",
    unitMhz: "МГц",
    unitGb: "ГБ",
};

const STRINGS_EN = {
    title: "Game Auto-Optimizer",
    hwNoNpu: "no Vela NPU",
    hwHasNpu: "Vela NPU",
    newGamesAutoOn: "Auto-Opt New Games: ON",
    newGamesAutoOff: "Auto-Opt New Games: OFF",
    recentAuto: (name) => `Auto-optimized new game: ${name}`,
    secLive: "Live Bottleneck Telemetry",
    lblGameGpu: "Game GPU",
    lblGsGpu: "Gamescope GPU",
    lblBigCpu: "Big+Prime CPU",
    lblLayers: "Layers / Proton",
    layerClean: "Clean",
    layerVela: "Vela GPU!",
    layerMh: "2x MangoHud",
    secActiveGame: "Selected Game Tuning",
    runningTag: "RUNNING",
    conflictsNone: "No conflicts · optimal",
    lblProfile: "Performance Profile",
    lblRes: "Render Resolution",
    modes: {
        auto: "Auto",
        performance: "Max FPS",
        balanced: "Balanced",
        quality: "Quality",
        compatible: "Compat",
        off: "Off",
    },
    resAuto: "Auto",
    btnOptimizeThis: "Optimize This Game",
    btnApplying: "Applying...",
    btnRestore: "Restore",
    btnOptShort: "Opt",
    btnEffectsOpen: (n) => `In-Game Effects (${n})`,
    btnEffectsNone: "In-Game Effects (no config yet)",
    btnAdvanced: "Advanced Manual Settings",
    cfgFileLbl: "Config:",
    cfgBackupBadge: ".orig.bak saved",
    cfgAutoOpt: "Auto",
    cfgLivePrefix: "disk:",
    btnResetEffects: "Reset",
    btnApplyDrawer: "Apply",
    advProton: "Proton / Runtime",
    advFex: "FEX-Emu Profile",
    advCores: "CPU Affinity",
    advCoresBig: "Big+Prime (4–7)",
    advCoresAll: "All Cores (0–7)",
    advGsFilter: "Gamescope Scaler",
    advGsAuto: "Auto",
    advGsLinear: "Linear 32x4",
    advGsNearest: "Nearest",
    advGsFsr: "FSR",
    advGsNis: "NIS",
    advFloat: "DXVK Float Emulation (DX9)",
    advPresent: "Vulkan Present Mode",
    advLatency: "Max Frame Latency",
    advThreads: "Shader Compiler Threads",
    advAsync: "DXVK Async / Sarek",
    advLaa: "Large Address Aware (32-bit)",
    advSteamRes: "Steam Resolution Override",
    advTurnipFix: "Turnip Cache-Coherent Fix",
    advOn: "On",
    advOff: "Off",
    advAuto: "Auto",
    advResetManual: "Reset",
    secLibrary: "Installed Games",
    btnOptAll: "Optimize All Games",
    btnRescan: "Scan",
    noGames: "No installed Steam games found.",
    okBadge: "OK",
    secRules: "Automatic Rules & New Games",
    tAutoNew: "Auto-Optimize New Games",
    tAutoNewDesc: "Automatically detects newly installed Steam games in the background and tunes Proton, FEX, DXVK, resolution & effects",
    tAutoLaunch: "Auto-Optimize on Launch",
    tAutoLaunchDesc: "Applies optimal DXVK/VKD3D, FEX, and clean layers before every Steam game launch (<25 ms)",
    tSyncRes: "Steam Resolution Override",
    tSyncResDesc: "Enforces render resolution via Steam/Gamescope (works even on games with binary display configs like FlatOut UC)",
    tBlockVela: "Block Vela GPU without NPU",
    tBlockVelaDesc: "Disables Vela SGSR3/Enhance GPU fallback on SoCs without NPU (+100..180% FPS on Adreno 640)",
    tBlockAparejo: "Block Duplicate MangoHud",
    tBlockAparejoDesc: "Prevents Aparejo from stacking a second libMangoHud.so layer over Gamescope mangoapp",
    tLinearGs: "Gamescope 32x4 Linear Scaler",
    tLinearGsDesc: "Uses the coalesced Adreno 640 Linear fast path instead of heavy double-upscale FSR",
    tSyncProton: "Auto-Select Best Proton",
    tSyncProtonDesc: "Picks Proton 11 (DXVK 2.7.1, 2.5x lower GPU load than Sarek) on Adreno 640 automatically",
    appliedToast: (n) => `Optimized (${n} action(s))`,
    appliedRunningToast: (n) => `Applied (${n}) · restart game to apply effects & resolution`,
    btnRestartGame: "Restart Game Now",
    restartingToast: "Restarting game...",
    allDoneToast: (n) => `Optimized ${n} game(s)`,
    restoredToast: "Settings & original config restored",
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

function OptionGroup({ label, options, value, onChange, disabled, cols = 3, accent = "#1a9fff", subtitle = "" }) {
    return h(
        "div",
        { style: { display: "flex", flexDirection: "column", gap: "4px", marginBottom: "7px" } },
        h(
            "div",
            { style: { display: "flex", alignItems: "center", justifyContent: "space-between", gap: "6px" } },
            h("div", { style: { fontSize: "11px", color: "#cbd5e1", fontWeight: 500 } }, label),
            subtitle
                ? h("div", { style: { fontSize: "10px", color: "#94a3b8", fontVariantNumeric: "tabular-nums" } }, subtitle)
                : null
        ),
        h(
            "div",
            {
                style: {
                    display: "grid",
                    gridTemplateColumns: `repeat(${cols}, 1fr)`,
                    gap: "4px",
                },
            },
            options.map((opt) => {
                const active = String(value) === String(opt.value);
                return h(
                    DFL.DialogButton,
                    {
                        key: String(opt.value),
                        disabled,
                        onClick: () => onChange(opt.value),
                        style: {
                            width: "100%",
                            minWidth: 0,
                            minHeight: "26px",
                            height: "auto",
                            lineHeight: "1.15",
                            padding: "5px 2px",
                            fontSize: "10.5px",
                            fontWeight: active ? 700 : 500,
                            background: active ? accent : "rgba(255,255,255,0.08)",
                            color: active ? "#07111e" : "#e2e8f0",
                            borderRadius: "6px",
                            boxSizing: "border-box",
                            whiteSpace: "nowrap",
                            overflow: "hidden",
                            textOverflow: "ellipsis",
                        },
                    },
                    opt.label
                );
            })
        )
    );
}

function cloneManual(m) {
    const base = Object.assign({}, DEFAULT_MANUAL, m || {});
    base.effects = Object.assign({}, (m && m.effects) || {});
    return base;
}

function AutoOptPanel() {
    const isRu = detectIsRu();
    const T = isRu ? STRINGS_RU : STRINGS_EN;

    const [state, setState] = SP_REACT.useState(null);
    const [live, setLive] = SP_REACT.useState(null);
    const [selectedAppid, setSelectedAppid] = SP_REACT.useState("");
    const [draftMode, setDraftMode] = SP_REACT.useState("auto");
    const [draftRes, setDraftRes] = SP_REACT.useState("auto");
    const [draftManual, setDraftManual] = SP_REACT.useState(() => cloneManual(null));
    const [showEffects, setShowEffects] = SP_REACT.useState(false);
    const [showAdvanced, setShowAdvanced] = SP_REACT.useState(false);
    const [busy, setBusy] = SP_REACT.useState(false);
    const [notice, setNotice] = SP_REACT.useState("");
    const [needsRestartAppid, setNeedsRestartAppid] = SP_REACT.useState("");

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
        setDraftManual(cloneManual(found.manual));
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
        window.setTimeout(() => setNotice((prev) => (prev === msg ? "" : prev)), 3600);
    };

    const onSelectGame = (item) => {
        setSelectedAppid(item.analysis.appid);
        setDraftMode(item.user_mode || "auto");
        setDraftRes(item.user_resolution || "auto");
        setDraftManual(cloneManual(item.manual));
    };

    const setManualField = (key, val) => {
        setDraftManual((prev) => Object.assign({}, prev, { [key]: val }));
    };

    const setEffectField = (effectId, val) => {
        setDraftManual((prev) => {
            const nextEff = Object.assign({}, prev.effects || {});
            if (val === "auto") {
                delete nextEff[effectId];
            } else {
                nextEff[effectId] = String(val);
            }
            return Object.assign({}, prev, { effects: nextEff });
        });
    };

    const onApplyGame = async (appid, mode, res, manualObj) => {
        setBusy(true);
        try {
            const st = await callBackend(
                "apply_game",
                String(appid),
                String(mode),
                String(res),
                true,
                manualObj || null
            );
            if (st) {
                setState(st);
                syncSelectionFromState(st, String(appid));
                const acts = st.last_result?.actions?.length || 1;
                const curRun = getRunningGame();
                if (curRun && curRun.appid === String(appid)) {
                    setNeedsRestartAppid(String(appid));
                    flashNotice(T.appliedRunningToast(acts));
                } else {
                    flashNotice(T.appliedToast(acts));
                }
            }
        } finally {
            setBusy(false);
        }
    };

    const onRestartRunningGame = (appid) => {
        const aid = Number(appid);
        if (!Number.isFinite(aid) || aid <= 0) return;
        flashNotice(T.restartingToast);
        setNeedsRestartAppid("");
        try {
            window.SteamClient?.Apps?.TerminateApp?.(aid, false);
            window.setTimeout(() => {
                try {
                    DFL.Navigation?.CloseSideMenus?.();
                    window.SteamClient?.Apps?.RunGame?.(String(aid), "", -1, 100);
                } catch {}
            }, 2400);
        } catch {}
    };

    const onRestoreGame = async (appid) => {
        setBusy(true);
        try {
            const st = await callBackend("restore_game", String(appid));
            if (st) {
                setState(st);
                syncSelectionFromState(st, String(appid));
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
                syncSelectionFromState(st, selectedAppid);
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
    const recentAuto = state?.recent_auto || [];
    const activeItem =
        games.find((g) => g.analysis.appid === selectedAppid) ||
        (running ? games.find((g) => g.analysis.appid === running.appid) : null) ||
        games[0] ||
        null;

    const modeKeys = ["auto", "performance", "balanced", "quality", "compatible", "off"];
    const resChoices = ["auto", "1280x800", "1440x900", "1600x1000", "1920x1200", "2560x1600"];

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

    const ig = activeItem?.ingame_config || null;
    const igPoints = ig?.points || [];
    const customEffectsCount = Object.keys(draftManual.effects || {}).length;
    const isD3D9 = activeItem && (activeItem.analysis.api === "d3d9" || activeItem.analysis.api === "d3d8");

    const protonOpts = [
        { value: "auto", label: T.advAuto },
        { value: "proton_11-arm64", label: "Proton 11" },
        { value: "armada-proton", label: "Armada" },
        { value: "native", label: "Native" },
    ];

    return h(
        "div",
        { style: { display: "flex", flexDirection: "column", gap: "4px" } },

        /* Hardware capability bar + new-game auto badge + flash notice */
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
                        { style: { display: "flex", alignItems: "center", justifyContent: "space-between", gap: "6px" } },
                        h(
                            "span",
                            { style: { fontSize: "10.5px", color: "#94a3b8" } },
                            `${Object.keys(hw.protons || {}).join(" / ") || "Proton"} · ${Math.round((hw.ram_mb || 6144) / 1024)} GB`
                        ),
                        h(
                            "span",
                            {
                                style: {
                                    fontSize: "9.5px",
                                    fontWeight: 700,
                                    padding: "1px 5px",
                                    borderRadius: "4px",
                                    background: cfg.auto_optimize_new_games !== false ? "rgba(52,211,153,0.16)" : "rgba(148,163,184,0.16)",
                                    color: cfg.auto_optimize_new_games !== false ? "#34d399" : "#94a3b8",
                                },
                            },
                            cfg.auto_optimize_new_games !== false ? T.newGamesAutoOn : T.newGamesAutoOff
                        )
                    ),
                    recentAuto.length
                        ? h(
                              "div",
                              { style: { fontSize: "10.5px", color: "#38bdf8", marginTop: "2px" } },
                              T.recentAuto(recentAuto[0].name)
                          )
                        : null,
                    notice
                        ? h(
                              "div",
                              {
                                  style: {
                                      marginTop: "3px",
                                      fontSize: "11px",
                                      fontWeight: 700,
                                      color: "#34d399",
                                  },
                              },
                              notice
                          )
                        : null
                )
            )
        ),

        /* Live Bottleneck Telemetry */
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
                                    { style: { fontSize: "11px", fontWeight: 600, color: "#34d399" } },
                                    T.conflictsNone
                                ),
                          h(
                              "div",
                              {
                                  style: {
                                      fontSize: "11px",
                                      color: "#cbd5e1",
                                      paddingTop: "3px",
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
                                          width: "100%",
                                          minWidth: 0,
                                          minHeight: "28px",
                                          height: "auto",
                                          lineHeight: "1.15",
                                          padding: "6px 3px",
                                          fontSize: "11px",
                                          fontWeight: active ? 700 : 500,
                                          background: active ? "#1a9fff" : "rgba(255,255,255,0.08)",
                                          color: active ? "#0b1220" : "#e2e8f0",
                                          boxSizing: "border-box",
                                          whiteSpace: "nowrap",
                                          overflow: "hidden",
                                          textOverflow: "ellipsis",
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
                                          width: "100%",
                                          minWidth: 0,
                                          minHeight: "26px",
                                          height: "auto",
                                          lineHeight: "1.15",
                                          padding: "5px 2px",
                                          fontSize: "10.5px",
                                          fontWeight: active ? 700 : 500,
                                          background: active ? "#38bdf8" : "rgba(255,255,255,0.08)",
                                          color: active ? "#0b1220" : "#e2e8f0",
                                          boxSizing: "border-box",
                                          whiteSpace: "nowrap",
                                          overflow: "hidden",
                                          textOverflow: "ellipsis",
                                      },
                                  },
                                  rc === "auto" ? T.resAuto : rc.replace("x", "×")
                              );
                          })
                      )
                  ),

                  /* Prominent Per-Game Optimize / Restore Action Bar */
                  h(
                      DFL.PanelSectionRow,
                      null,
                      h(
                          "div",
                          { style: { display: "grid", gridTemplateColumns: "minmax(0, 1fr) 74px", gap: "6px", marginTop: "2px", width: "100%" } },
                          h(
                              DFL.DialogButton,
                              {
                                  disabled: busy,
                                  onClick: () => onApplyGame(activeItem.analysis.appid, draftMode, draftRes, draftManual),
                                  style: {
                                      width: "100%",
                                      minWidth: 0,
                                      minHeight: "34px",
                                      height: "auto",
                                      lineHeight: "1.2",
                                      padding: "8px 6px",
                                      fontSize: "11.5px",
                                      fontWeight: 700,
                                      background: "#22c55e",
                                      color: "#052e16",
                                      borderRadius: "7px",
                                      boxSizing: "border-box",
                                      whiteSpace: "nowrap",
                                      overflow: "hidden",
                                      textOverflow: "ellipsis",
                                  },
                              },
                              busy ? T.btnApplying : T.btnOptimizeThis
                          ),
                          h(
                              DFL.DialogButton,
                              {
                                  disabled: busy,
                                  onClick: () => onRestoreGame(activeItem.analysis.appid),
                                  style: {
                                      width: "100%",
                                      minWidth: 0,
                                      minHeight: "34px",
                                      height: "auto",
                                      lineHeight: "1.2",
                                      padding: "8px 4px",
                                      fontSize: "11px",
                                      fontWeight: 600,
                                      background: "rgba(255,255,255,0.1)",
                                      color: "#e2e8f0",
                                      borderRadius: "7px",
                                      boxSizing: "border-box",
                                      whiteSpace: "nowrap",
                                  },
                              },
                              T.btnRestore
                          )
                      ),
                      running?.appid === activeItem.analysis.appid && needsRestartAppid === activeItem.analysis.appid
                          ? h(
                                DFL.DialogButton,
                                {
                                    disabled: busy,
                                    onClick: () => onRestartRunningGame(activeItem.analysis.appid),
                                    style: {
                                        width: "100%",
                                        minWidth: 0,
                                        minHeight: "30px",
                                        height: "auto",
                                        lineHeight: "1.2",
                                        marginTop: "6px",
                                        padding: "6px 8px",
                                        fontSize: "11px",
                                        fontWeight: 700,
                                        background: "rgba(251,191,36,0.22)",
                                        border: "1px solid rgba(251,191,36,0.65)",
                                        color: "#fde68a",
                                        borderRadius: "7px",
                                        boxSizing: "border-box",
                                    },
                                },
                                T.btnRestartGame
                            )
                          : null
                  ),

                  /* Collapsible In-Game Graphics Effects (NVIDIA-Style Config Interaction Points) */
                  h(
                      DFL.PanelSectionRow,
                      null,
                      h(
                          DFL.DialogButton,
                          {
                              onClick: () => setShowEffects((v) => !v),
                              style: {
                                  width: "100%",
                                  textAlign: "left",
                                  padding: "7px 9px",
                                  fontSize: "11.5px",
                                  fontWeight: 600,
                                  background: showEffects ? "rgba(56,189,248,0.16)" : "rgba(255,255,255,0.06)",
                                  border: showEffects ? "1px solid rgba(56,189,248,0.45)" : "1px solid rgba(255,255,255,0.08)",
                                  borderRadius: "7px",
                                  color: "#f8fafc",
                                  display: "flex",
                                  alignItems: "center",
                                  justifyContent: "space-between",
                              },
                          },
                          h(
                              "span",
                              null,
                              ig?.found
                                  ? `${T.btnEffectsOpen(igPoints.length)}${customEffectsCount ? ` · ${customEffectsCount}*` : ""}`
                                  : T.btnEffectsNone
                          ),
                          h("span", { style: { fontSize: "11px", color: "#94a3b8" } }, showEffects ? "▲" : "▼")
                      ),
                      showEffects
                          ? h(
                                "div",
                                {
                                    style: {
                                        marginTop: "6px",
                                        padding: "8px 9px",
                                        borderRadius: "8px",
                                        background: "rgba(15,23,42,0.55)",
                                        border: "1px solid rgba(255,255,255,0.09)",
                                        display: "flex",
                                        flexDirection: "column",
                                        gap: "4px",
                                    },
                                },
                                ig?.found
                                    ? h(
                                          SP_REACT.Fragment,
                                          null,
                                          h(
                                              "div",
                                              {
                                                  style: {
                                                      display: "flex",
                                                      alignItems: "center",
                                                      justifyContent: "space-between",
                                                      gap: "6px",
                                                      marginBottom: "4px",
                                                      paddingBottom: "5px",
                                                      borderBottom: "1px solid rgba(255,255,255,0.08)",
                                                  },
                                              },
                                              h(
                                                  "div",
                                                  {
                                                      style: {
                                                          fontSize: "10.5px",
                                                          color: "#94a3b8",
                                                          overflow: "hidden",
                                                          textOverflow: "ellipsis",
                                                          whiteSpace: "nowrap",
                                                      },
                                                  },
                                                  `${T.cfgFileLbl} ${ig.file_short}`
                                              ),
                                              ig.has_backup
                                                  ? h(
                                                        "span",
                                                        {
                                                            style: {
                                                                fontSize: "9.5px",
                                                                fontWeight: 600,
                                                                padding: "1px 5px",
                                                                borderRadius: "4px",
                                                                background: "rgba(52,211,153,0.16)",
                                                                color: "#34d399",
                                                                flexShrink: 0,
                                                            },
                                                        },
                                                        T.cfgBackupBadge
                                                    )
                                                  : null
                                          ),
                                          igPoints.map((pt) => {
                                              const effSel = (draftManual.effects || {})[pt.id] || "auto";
                                              const opts = [
                                                  { value: "auto", label: T.cfgAutoOpt },
                                                  ...(pt.options || []).map((o) => ({
                                                      value: o.value,
                                                      label: isRu ? o.label_ru : o.label_en,
                                                  })),
                                              ];
                                              const curOpt = (pt.options || []).find((o) => String(o.value) === String(pt.current));
                                              const curLbl = curOpt ? (isRu ? curOpt.label_ru : curOpt.label_en) : pt.current;
                                              return h(OptionGroup, {
                                                  key: pt.id,
                                                  label: isRu ? pt.label_ru : pt.label_en,
                                                  subtitle: `${T.cfgLivePrefix} ${curLbl}`,
                                                  options: opts,
                                                  value: effSel,
                                                  disabled: busy,
                                                  cols: Math.min(4, opts.length),
                                                  accent: "#38bdf8",
                                                  onChange: (v) => setEffectField(pt.id, v),
                                              });
                                          }),
                                          h(
                                              "div",
                                              { style: { display: "grid", gridTemplateColumns: "1fr 1fr", gap: "5px", marginTop: "2px" } },
                                              h(
                                                  DFL.DialogButton,
                                                  {
                                                      disabled: busy,
                                                      onClick: () => setManualField("effects", {}),
                                                      style: {
                                                          minWidth: 0,
                                                          padding: "6px 4px",
                                                          fontSize: "10.5px",
                                                          background: "rgba(255,255,255,0.08)",
                                                          color: "#cbd5e1",
                                                      },
                                                  },
                                                  T.btnResetEffects
                                              ),
                                              h(
                                                  DFL.DialogButton,
                                                  {
                                                      disabled: busy,
                                                      onClick: () => onApplyGame(activeItem.analysis.appid, draftMode, draftRes, draftManual),
                                                      style: {
                                                          minWidth: 0,
                                                          padding: "6px 4px",
                                                          fontSize: "10.5px",
                                                          fontWeight: 700,
                                                          background: "#22c55e",
                                                          color: "#052e16",
                                                      },
                                                  },
                                                  T.btnApplyDrawer
                                              )
                                          )
                                      )
                                    : h(
                                          "div",
                                          { style: { fontSize: "11px", color: "#94a3b8", lineHeight: 1.35 } },
                                          isRu ? (ig?.hint_ru || "") : (ig?.hint_en || "")
                                      )
                            )
                          : null
                  ),

                  /* Collapsible Advanced Manual Settings */
                  h(
                      DFL.PanelSectionRow,
                      null,
                      h(
                          DFL.DialogButton,
                          {
                              onClick: () => setShowAdvanced((v) => !v),
                              style: {
                                  width: "100%",
                                  textAlign: "left",
                                  padding: "7px 9px",
                                  fontSize: "11.5px",
                                  fontWeight: 600,
                                  background: showAdvanced ? "rgba(26,159,255,0.16)" : "rgba(255,255,255,0.06)",
                                  border: showAdvanced ? "1px solid rgba(26,159,255,0.45)" : "1px solid rgba(255,255,255,0.08)",
                                  borderRadius: "7px",
                                  color: "#f8fafc",
                                  display: "flex",
                                  alignItems: "center",
                                  justifyContent: "space-between",
                              },
                          },
                          h("span", null, T.btnAdvanced),
                          h("span", { style: { fontSize: "11px", color: "#94a3b8" } }, showAdvanced ? "▲" : "▼")
                      ),
                      showAdvanced
                          ? h(
                                "div",
                                {
                                    style: {
                                        marginTop: "6px",
                                        padding: "8px 9px",
                                        borderRadius: "8px",
                                        background: "rgba(15,23,42,0.55)",
                                        border: "1px solid rgba(255,255,255,0.09)",
                                        display: "flex",
                                        flexDirection: "column",
                                    },
                                },
                                h(OptionGroup, {
                                    label: T.advProton,
                                    options: protonOpts,
                                    value: draftManual.compat_tool,
                                    disabled: busy,
                                    cols: 2,
                                    onChange: (v) => setManualField("compat_tool", v),
                                }),
                                h(OptionGroup, {
                                    label: T.advFex,
                                    options: [
                                        { value: "auto", label: T.advAuto },
                                        { value: "fast", label: "Fast" },
                                        { value: "default", label: "Default" },
                                        { value: "compatible", label: "Compat" },
                                    ],
                                    value: draftManual.fex_profile,
                                    disabled: busy,
                                    cols: 4,
                                    onChange: (v) => setManualField("fex_profile", v),
                                }),
                                h(OptionGroup, {
                                    label: T.advCores,
                                    options: [
                                        { value: "big", label: T.advCoresBig },
                                        { value: "all", label: T.advCoresAll },
                                    ],
                                    value: draftManual.cores,
                                    disabled: busy,
                                    cols: 2,
                                    onChange: (v) => setManualField("cores", v),
                                }),
                                h(OptionGroup, {
                                    label: T.advGsFilter,
                                    options: [
                                        { value: -1, label: T.advGsAuto },
                                        { value: 0, label: T.advGsLinear },
                                        { value: 1, label: T.advGsNearest },
                                        { value: 2, label: T.advGsFsr },
                                        { value: 3, label: T.advGsNis },
                                    ],
                                    value: draftManual.gs_filter,
                                    disabled: busy,
                                    cols: 3,
                                    onChange: (v) => setManualField("gs_filter", Number(v)),
                                }),
                                isD3D9
                                    ? h(OptionGroup, {
                                          label: T.advFloat,
                                          options: [
                                              { value: "auto", label: T.advAuto },
                                              { value: "Strict", label: "Strict" },
                                              { value: "True", label: "True" },
                                              { value: "False", label: "False" },
                                          ],
                                          value: draftManual.dxvk_float_emulation,
                                          disabled: busy,
                                          cols: 4,
                                          onChange: (v) => setManualField("dxvk_float_emulation", v),
                                      })
                                    : null,
                                h(OptionGroup, {
                                    label: T.advPresent,
                                    options: [
                                        { value: "auto", label: T.advAuto },
                                        { value: "mailbox", label: "mailbox" },
                                        { value: "fifo", label: "fifo" },
                                        { value: "immediate", label: "immed." },
                                    ],
                                    value: draftManual.present_mode,
                                    disabled: busy,
                                    cols: 4,
                                    onChange: (v) => setManualField("present_mode", v),
                                }),
                                h(OptionGroup, {
                                    label: T.advLatency,
                                    options: [
                                        { value: 0, label: T.advAuto },
                                        { value: 1, label: "1" },
                                        { value: 2, label: "2" },
                                        { value: 3, label: "3" },
                                    ],
                                    value: draftManual.max_frame_latency,
                                    disabled: busy,
                                    cols: 4,
                                    onChange: (v) => setManualField("max_frame_latency", Number(v)),
                                }),
                                h(OptionGroup, {
                                    label: T.advThreads,
                                    options: [
                                        { value: 0, label: T.advAuto },
                                        { value: 2, label: "2" },
                                        { value: 3, label: "3" },
                                        { value: 4, label: "4" },
                                    ],
                                    value: draftManual.compiler_threads,
                                    disabled: busy,
                                    cols: 4,
                                    onChange: (v) => setManualField("compiler_threads", Number(v)),
                                }),
                                h(OptionGroup, {
                                    label: T.advAsync,
                                    options: [
                                        { value: "auto", label: T.advAuto },
                                        { value: "on", label: T.advOn },
                                        { value: "off", label: T.advOff },
                                    ],
                                    value: draftManual.dxvk_async,
                                    disabled: busy,
                                    cols: 3,
                                    onChange: (v) => setManualField("dxvk_async", v),
                                }),
                                h(OptionGroup, {
                                    label: T.advLaa,
                                    options: [
                                        { value: "auto", label: T.advAuto },
                                        { value: "on", label: T.advOn },
                                        { value: "off", label: T.advOff },
                                    ],
                                    value: draftManual.large_address_aware,
                                    disabled: busy,
                                    cols: 3,
                                    onChange: (v) => setManualField("large_address_aware", v),
                                }),
                                h(OptionGroup, {
                                    label: T.advSteamRes,
                                    options: [
                                        { value: "auto", label: T.advAuto },
                                        { value: "on", label: T.advOn },
                                        { value: "off", label: T.advOff },
                                    ],
                                    value: draftManual.steam_res_override,
                                    disabled: busy,
                                    cols: 3,
                                    onChange: (v) => setManualField("steam_res_override", v),
                                }),
                                h(OptionGroup, {
                                    label: T.advTurnipFix,
                                    options: [
                                        { value: "true", label: T.advOn },
                                        { value: "false", label: T.advOff },
                                    ],
                                    value: String(Boolean(draftManual.turnip_cache_fix)),
                                    disabled: busy,
                                    cols: 2,
                                    onChange: (v) => setManualField("turnip_cache_fix", v === "true"),
                                }),
                                h(
                                    "div",
                                    { style: { display: "grid", gridTemplateColumns: "1fr 1.2fr", gap: "5px", marginTop: "2px" } },
                                    h(
                                        DFL.DialogButton,
                                        {
                                            disabled: busy,
                                            onClick: () =>
                                                setDraftManual((prev) =>
                                                    Object.assign({}, DEFAULT_MANUAL, { effects: prev.effects || {} })
                                                ),
                                            style: {
                                                minWidth: 0,
                                                padding: "6px 4px",
                                                fontSize: "10.5px",
                                                background: "rgba(255,255,255,0.08)",
                                                color: "#cbd5e1",
                                            },
                                        },
                                        T.advResetManual
                                    ),
                                    h(
                                        DFL.DialogButton,
                                        {
                                            disabled: busy,
                                            onClick: () => onApplyGame(activeItem.analysis.appid, draftMode, draftRes, draftManual),
                                            style: {
                                                minWidth: 0,
                                                padding: "6px 4px",
                                                fontSize: "10.5px",
                                                fontWeight: 700,
                                                background: "#22c55e",
                                                color: "#052e16",
                                            },
                                        },
                                        T.btnApplyDrawer
                                    )
                                )
                            )
                          : null
                  )
              )
            : null,

        /* Installed Games Library (with 1-tap individual Optimize button per row!) */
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
                      const hasCfg = Boolean(item.ingame_config?.found);
                      return h(
                          DFL.PanelSectionRow,
                          { key: item.analysis.appid },
                          h(
                              "div",
                              {
                                  style: {
                                      display: "grid",
                                      gridTemplateColumns: "minmax(0, 1fr) 54px",
                                      alignItems: "stretch",
                                      gap: "5px",
                                      width: "100%",
                                  },
                              },
                              h(
                                  DFL.DialogButton,
                                  {
                                      onClick: () => onSelectGame(item),
                                      style: {
                                          width: "100%",
                                          minWidth: 0,
                                          minHeight: "42px",
                                          height: "auto",
                                          lineHeight: "1.2",
                                          textAlign: "left",
                                          padding: "6px 8px",
                                          background: sel ? "rgba(26,159,255,0.18)" : "rgba(255,255,255,0.05)",
                                          border: sel ? "1px solid rgba(56,189,248,0.6)" : "1px solid rgba(255,255,255,0.07)",
                                          borderRadius: "7px",
                                          color: "#f8fafc",
                                          boxSizing: "border-box",
                                      },
                                  },
                                  h(
                                      "div",
                                      { style: { display: "flex", alignItems: "center", justifyContent: "space-between", gap: "5px", width: "100%" } },
                                      h(
                                          "div",
                                          { style: { minWidth: 0, flex: 1 } },
                                          h(
                                              "div",
                                              {
                                                  style: {
                                                      fontSize: "11.5px",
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
                                              {
                                                  style: {
                                                      fontSize: "10px",
                                                      color: "#94a3b8",
                                                      overflow: "hidden",
                                                      textOverflow: "ellipsis",
                                                      whiteSpace: "nowrap",
                                                  },
                                              },
                                              `${String(item.analysis.api || "").toUpperCase()} · ${item.plan.resolution}${hasCfg ? " · CFG" : ""}`
                                          )
                                      ),
                                      h(
                                          "span",
                                          {
                                              style: {
                                                  fontSize: "10px",
                                                  fontWeight: 700,
                                                  padding: "2px 5px",
                                                  borderRadius: "5px",
                                                  background: cCount > 0 ? "rgba(248,113,113,0.22)" : "rgba(52,211,153,0.18)",
                                                  color: cCount > 0 ? "#fca5a5" : "#34d399",
                                                  flexShrink: 0,
                                              },
                                          },
                                          cCount > 0 ? `! ${cCount}` : T.okBadge
                                      )
                                  )
                              ),
                              h(
                                  DFL.DialogButton,
                                  {
                                      disabled: busy,
                                      onClick: () =>
                                          onApplyGame(
                                              item.analysis.appid,
                                              item.user_mode || "auto",
                                              item.user_resolution || "auto",
                                              item.manual || null
                                          ),
                                      style: {
                                          width: "100%",
                                          minWidth: 0,
                                          minHeight: "42px",
                                          height: "auto",
                                          lineHeight: "1.1",
                                          padding: "6px 4px",
                                          fontSize: "11px",
                                          fontWeight: 700,
                                          background: "rgba(34,197,94,0.2)",
                                          border: "1px solid rgba(52,211,153,0.45)",
                                          borderRadius: "7px",
                                          color: "#4ade80",
                                          boxSizing: "border-box",
                                          whiteSpace: "nowrap",
                                      },
                                  },
                                  T.btnOptShort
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
                    label: T.tAutoNew,
                    description: T.tAutoNewDesc,
                    checked: Boolean(cfg.auto_optimize_new_games ?? true),
                    disabled: busy,
                    onChange: (v) => onToggleRule("auto_optimize_new_games", v),
                })
            ),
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
                    label: T.tSyncRes,
                    description: T.tSyncResDesc,
                    checked: Boolean(cfg.sync_steam_resolution ?? true),
                    disabled: busy,
                    onChange: (v) => onToggleRule("sync_steam_resolution", v),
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
