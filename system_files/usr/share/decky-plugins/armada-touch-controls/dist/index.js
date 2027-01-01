const manifest = { name: "Armada Touch Controls" };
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

function getSteamNick() {
    try {
        const u = window.App?.m_CurrentUser;
        if (u?.strDisplayName) return String(u.strDisplayName);
        const sum = window.friendStore?.self?.persona?.m_strPlayerName;
        if (sum) return String(sum);
    } catch {}
    return "";
}

const STRINGS_RU = {
    title: "Наэкранный геймпад",
    tabControls: "Пад",
    tabTune: "Тюнинг",
    tabCommunity: "База",
    tabShare: "Выгрузить",
    statusActive: "Активен в игре",
    statusPreview: "Предпросмотр",
    statusEditing: "Редактор на экране",
    statusGamepad: "Скрыт: подключён геймпад",
    statusHiddenGame: "Скрыт для этой игры",
    statusOverlay: "Пауза (меню Steam)",
    statusNoGame: "Ожидает запуска игры",
    statusDisabled: "Отключён",
    secCurrentGame: "Текущая игра",
    hideThisGame: "Не показывать в этой игре",
    hideThisGameDesc: (name, id) => `${name} (${id})`,
    gameLayoutLabel: "Раскладка для этой игры",
    gameLayoutAuto: (det) => `Авто (${det})`,
    noRunningGameDesc: "Запустите игру, чтобы сохранить настройки отдельно для неё",
    openEditorBtn: "Открыть редактор (стиль Steam Link)",
    openEditorDesc: "Лоток (Геймпад / Клавиатура / Шаблоны форм), свои названия кнопок (RU/EN), ресайз за углы/щипком, RGBA-цвет и прозрачность",
    closeEditorBtn: "Закрыть редактор",
    saveGameBtn: "Сохранить профиль игры",
    saveGameSaved: "Профиль игры сохранён ✓",
    resetGameBtn: "Сбросить профиль игры",
    gameProfileBadge: "Личный профиль",
    secGeneral: "Основные",
    masterEnable: "Наэкранное управление",
    masterEnableDesc: "Показывать сенсорный контроллер поверх игр",
    autoHideGamepad: "Скрывать при геймпаде",
    autoHideGamepadDesc: "Автоматически скрывать при подключении BT или USB геймпада",
    autoHideGamepadConnected: (gp) => `Обнаружен: ${gp}`,
    previewToggle: "Предпросмотр на экране",
    previewToggleDesc: "Показать кнопки сейчас для примерки раскладки",
    secLayout: "Раскладка и внешний вид",
    layoutLabel: "Раскладка по умолчанию",
    layoutAuto: "Авто (по жанру игры)",
    layoutSteamDeck: "Steam Deck (2 тачпада + L4/R4)",
    layoutHybridFps: "Гибрид Шутер (стик + тач-обзор)",
    layoutKbdFps: "ПК Клавиатура + Мышь (WASD)",
    layoutKbdRpg: "Клавиатура RPG / Стратегия",
    layoutFlatout: "FlatOut / Гонки (педали + руль)",
    layoutRacing: "Гонки (стик + триггеры)",
    layoutFull: "Полный геймпад",
    layoutCompact: "Компактная (2D / углы)",
    layoutShooter: "Шутер (2 стика + триггеры)",
    shortSteamDeck: "Steam Deck",
    shortHybridFps: "Гибрид FPS",
    shortKbdFps: "ПК WASD",
    shortKbdRpg: "RPG Клав.",
    shortFlatout: "FlatOut",
    shortRacing: "Гонки",
    shortFull: "Полный",
    shortCompact: "Компакт",
    shortShooter: "Шутер",
    shortCustom: "Своя",
    opacityLabel: "Прозрачность",
    scaleLabel: "Размер кнопок",
    floatingStick: "Плавающий центр стика",
    floatingStickDesc: "Центр левого стика подстраивается под касание пальца",
    autoMenuLayout: "Стандартный пад в меню",
    autoMenuLayoutDesc: "Полный геймпад в меню, авто-переход в игровую раскладку в заезде/бою",
    secTouchAim: "Тачпады Steam Deck и Гибрид-обзор",
    aimModeLabel: "Режим правого тач-обзора",
    aimModeStick: "Правый стик (все игры с геймпадом)",
    aimModeMouse: "Мышь 1:1 (ПК-шутеры)",
    aimSensLabel: "Чувствительность обзора / тачпада",
    tpLeftLabel: "Левый тачпад (PAD L)",
    tpRightLabel: "Правый тачпад (PAD R)",
    tpDpad: "Крестовина (D-Pad)",
    tpScroll: "Колесо прокрутки",
    tpMouse: "Мышь + тап-клик",
    tpStickL: "Левый стик",
    tpStickR: "Правый стик (камера)",
    secCustomList: "Сохранённые свои раскладки",
    applyBtn: "Применить",
    deleteBtn: "Удалить",
    secHiddenList: "Скрытые игры",
    restoreBtn: (name) => `Показать снова: ${name}`,
    /* Community tab */
    commFilterThis: "Эта игра",
    commFilterAll: "Все игры",
    commRefresh: "Обновить",
    commLoading: "Загрузка онлайн-базы...",
    commEmptyGame: "Для этой игры пока нет раскладок — будьте первым в «Выгрузить»!",
    commEmptyAll: "Не удалось загрузить базу (проверьте интернет).",
    commAuthor: (nick) => `Автор: ${nick}`,
    commCtrls: (n) => `${n} эл.`,
    commDownload: "Скачать и применить",
    commApplied: "Установлено ✓",
    commUniversal: "Универсальные",
    /* Share tab */
    secPublish: "Выгрузить раскладку в онлайн",
    shareNickLabel: "Ваш Steam-ник (автор)",
    shareScopeLabel: "Привязка к игре",
    shareScopeGame: (name, id) => `Текущая: ${name} (${id})`,
    shareScopeUniversal: "Универсальная (для всех игр)",
    shareTitleLabel: "Название раскладки",
    shareTitlePlaceholder: "Напр.: Мобильный шутер 3 пальца",
    shareDescLabel: "Краткое описание",
    shareDescPlaceholder: "Удобно для прицеливания и уклонений...",
    publishBtn: "Выгрузить в общую базу",
    publishingBtn: "Выгрузка...",
    publishSuccessDirect: "Опубликовано в онлайн-базе! Все игроки увидят её через пару секунд.",
    publishBrowserHint: "Нажмите кнопку ниже (или отсканируйте QR) и кликните «Submit new issue» на GitHub — раскладка сразу появится в онлайн-базе с вашим Steam-ником!",
    openBrowserBtn: "Открыть публикацию на GitHub",
    copyCodeBtn: "Код раскладки (ARMADA1)",
    secImport: "Импорт по коду (ARMADA1)",
    importPlaceholder: "Вставьте код ARMADA1:...",
    importBtn: "Импортировать и применить",
    importOk: (title, author) => `Импортировано: ${title} (${author})`,
    secAuth: "Прямая выгрузка в 1 клик (опционально)",
    tokenLabel: "GitHub Token (для мгновенной выгрузки без браузера)",
    apiUrlLabel: "Или свой URL сервера базы",
    saveAuthBtn: "Сохранить настройки выгрузки",
    authSaved: "Сохранено ✓",
    authConfigured: "Токен сохранён (прямая выгрузка активна)",
};

const STRINGS_EN = {
    title: "Touch Controls",
    tabControls: "Pad",
    tabTune: "Tune",
    tabCommunity: "Online",
    tabShare: "Share",
    statusActive: "Active in game",
    statusPreview: "On-screen preview",
    statusEditing: "Visual editor active",
    statusGamepad: "Hidden: gamepad connected",
    statusHiddenGame: "Hidden for this game",
    statusOverlay: "Paused (Steam overlay)",
    statusNoGame: "Waiting for a game",
    statusDisabled: "Disabled",
    secCurrentGame: "Current game",
    hideThisGame: "Hide in this game",
    hideThisGameDesc: (name, id) => `${name} (${id})`,
    gameLayoutLabel: "Layout for this game",
    gameLayoutAuto: (det) => `Auto (${det})`,
    noRunningGameDesc: "Launch a game to save a dedicated per-game profile",
    openEditorBtn: "Open Layout Editor (Steam Link Style)",
    openEditorDesc: "Tray (Gamepad / Keyboard / Shape Templates), custom button names (EN/RU), corner/pinch resize, RGBA color, opacity & toggle",
    closeEditorBtn: "Exit Editor",
    saveGameBtn: "Save Profile for This Game",
    saveGameSaved: "Game profile saved ✓",
    resetGameBtn: "Reset Game Profile",
    gameProfileBadge: "Saved profile",
    secGeneral: "Controls",
    masterEnable: "On-screen gamepad",
    masterEnableDesc: "Display multi-touch controls over running games",
    autoHideGamepad: "Auto-hide with gamepad",
    autoHideGamepadDesc: "Automatically hide when any Bluetooth or USB gamepad is connected",
    autoHideGamepadConnected: (gp) => `Detected: ${gp}`,
    previewToggle: "Preview on screen",
    previewToggleDesc: "Show controls right now while adjusting layout and size",
    secLayout: "Layout & appearance",
    layoutLabel: "Default layout",
    layoutAuto: "Auto (match game genre)",
    layoutSteamDeck: "Steam Deck (Dual Touchpads + Paddles)",
    layoutHybridFps: "Hybrid FPS (Left Stick + Right Touch Aim)",
    layoutKbdFps: "PC Keyboard + Mouse (WASD)",
    layoutKbdRpg: "Keyboard RPG / Strategy",
    layoutFlatout: "FlatOut / Racing (Pedals + Steer)",
    layoutRacing: "Racing (Stick + Triggers)",
    layoutFull: "Full gamepad",
    layoutCompact: "Compact (2D / corners)",
    layoutShooter: "Shooter (Dual sticks + triggers)",
    shortSteamDeck: "Steam Deck",
    shortHybridFps: "Hybrid FPS",
    shortKbdFps: "PC WASD",
    shortKbdRpg: "RPG KBD",
    shortFlatout: "FlatOut",
    shortRacing: "Racing",
    shortFull: "Full",
    shortCompact: "Compact",
    shortShooter: "Shooter",
    shortCustom: "Custom",
    opacityLabel: "Opacity",
    scaleLabel: "Button scale",
    floatingStick: "Floating stick origin",
    floatingStickDesc: "Anchor left analog stick center where your thumb lands",
    autoMenuLayout: "Standard pad in menus",
    autoMenuLayoutDesc: "Full gamepad in menus; auto-switches to gameplay layout in action",
    secTouchAim: "Steam Deck Touchpads & Hybrid Aim",
    aimModeLabel: "Right touch-aim output",
    aimModeStick: "Right Stick (works in all gamepad games)",
    aimModeMouse: "Raw Mouse 1:1 (PC shooters)",
    aimSensLabel: "Aim / trackpad sensitivity",
    tpLeftLabel: "Left Touchpad (PAD L)",
    tpRightLabel: "Right Touchpad (PAD R)",
    tpDpad: "D-Pad (4/8-way)",
    tpScroll: "Scroll Wheel",
    tpMouse: "Mouse + Tap Click",
    tpStickL: "Left Stick",
    tpStickR: "Right Stick (Camera)",
    secCustomList: "Saved custom layouts",
    applyBtn: "Apply",
    deleteBtn: "Delete",
    secHiddenList: "Hidden games",
    restoreBtn: (name) => `Restore: ${name}`,
    /* Community tab */
    commFilterThis: "This Game",
    commFilterAll: "All Games",
    commRefresh: "Refresh",
    commLoading: "Loading online layouts...",
    commEmptyGame: "No community layouts for this game yet — publish yours in Share!",
    commEmptyAll: "Could not load online layouts (check internet connection).",
    commAuthor: (nick) => `By ${nick}`,
    commCtrls: (n) => `${n} ctrls`,
    commDownload: "Download & Apply",
    commApplied: "Applied ✓",
    commUniversal: "Universal",
    /* Share tab */
    secPublish: "Publish Layout Online",
    shareNickLabel: "Steam Nickname (author)",
    shareScopeLabel: "Target game",
    shareScopeGame: (name, id) => `Current: ${name} (${id})`,
    shareScopeUniversal: "Universal (all games)",
    shareTitleLabel: "Layout title",
    shareTitlePlaceholder: "e.g. 3-Finger Hybrid FPS",
    shareDescLabel: "Short description",
    shareDescPlaceholder: "Great for touch aiming and dodging...",
    publishBtn: "Publish to Community",
    publishingBtn: "Publishing...",
    publishSuccessDirect: "Published to the online database! Everyone can download it now.",
    publishBrowserHint: "Click below to open the pre-filled GitHub publish page and press 'Submit new issue' — your layout will instantly appear in the Community tab under your Steam nickname!",
    openBrowserBtn: "Open GitHub Publish Page",
    copyCodeBtn: "Share Code (ARMADA1)",
    secImport: "Import Share Code (ARMADA1)",
    importPlaceholder: "Paste ARMADA1:... code",
    importBtn: "Import & Apply",
    importOk: (title, author) => `Imported: ${title} (${author})`,
    secAuth: "1-Tap Direct Upload (Optional)",
    tokenLabel: "GitHub Token (enables silent 1-tap upload)",
    apiUrlLabel: "Or custom Community Relay URL",
    saveAuthBtn: "Save Upload Settings",
    authSaved: "Saved ✓",
    authConfigured: "Token configured (direct 1-tap upload enabled)",
};

function getStrings() {
    return detectIsRu() ? STRINGS_RU : STRINGS_EN;
}

function shortLayoutName(id, T) {
    const t = T || getStrings();
    if (String(id || "").startsWith("custom:")) return t.shortCustom;
    switch (id) {
        case "steamdeck":  return t.shortSteamDeck;
        case "hybrid_fps": return t.shortHybridFps;
        case "kbd_fps":    return t.shortKbdFps;
        case "kbd_rpg":    return t.shortKbdRpg;
        case "flatout":    return t.shortFlatout;
        case "racing":     return t.shortRacing;
        case "compact":    return t.shortCompact;
        case "shooter":    return t.shortShooter;
        case "custom":     return t.shortCustom;
        default:           return t.shortFull;
    }
}

function getRunningGame() {
    try {
        const running = DFL.Router?.MainRunningApp ?? window.Router?.MainRunningApp;
        if (!running?.appid) return null;
        const appid = String(running.appid);
        let name = running.display_name || running.displayName || "";
        let tags = [];
        try {
            const ov = window.appStore?.GetAppOverviewByAppID?.(Number(appid));
            if (ov) {
                if (!name) name = ov.display_name || "";
                if (Array.isArray(ov.store_tag)) tags = ov.store_tag.map(Number).filter(Number.isFinite);
            }
        } catch {}
        if (!name) {
            try {
                const details = window.appDetailsStore?.GetAppDetails?.(Number(appid));
                name = details?.strDisplayName || "";
            } catch {}
        }
        return { appid, name: name || `App ${appid}`, tags };
    } catch {
        return null;
    }
}

function formatStatus(state, T) {
    const t = T || getStrings();
    if (!state) return { text: t.statusNoGame, dot: "#94a3b8" };
    const eff = shortLayoutName(state.effective_layout || state.layout || "full", t);
    switch (state.reason) {
        case "editing":
            return { text: `${t.statusEditing} · ${eff}`, dot: "#22d3ee" };
        case "active":
            return { text: `${t.statusActive} · ${eff}`, dot: "#34d399" };
        case "preview":
            return { text: `${t.statusPreview} · ${eff}`, dot: "#38bdf8" };
        case "gamepad_connected":
            return {
                text: state.gamepad_name ? `${t.statusGamepad} (${state.gamepad_name})` : t.statusGamepad,
                dot: "#fbbf24",
            };
        case "hidden_for_game":
            return { text: t.statusHiddenGame, dot: "#fbbf24" };
        case "steam_overlay":
            return { text: `${t.statusOverlay} · ${eff}`, dot: "#94a3b8" };
        case "disabled":
            return { text: t.statusDisabled, dot: "#64748b" };
        default:
            return { text: t.statusNoGame, dot: "#94a3b8" };
    }
}

function openExternalUrl(url) {
    try {
        if (DFL.Navigation?.NavigateToExternalWeb) {
            DFL.Navigation.NavigateToExternalWeb(url);
            return;
        }
        if (window.SteamClient?.System?.OpenInSystemBrowser) {
            window.SteamClient.System.OpenInSystemBrowser(url);
            return;
        }
        window.open(url, "_blank");
    } catch {}
}

const h = SP_REACT.createElement;

function TouchControlsTitle() {
    const T = getStrings();
    return h("div", { style: { fontWeight: 600 } }, T.title);
}

function TouchControlsPanel() {
    const T = getStrings();
    const [tab, setTab] = SP_REACT.useState("controls");
    const [state, setState] = SP_REACT.useState(null);
    const [game, setGame] = SP_REACT.useState(() => getRunningGame());
    const [savedMsg, setSavedMsg] = SP_REACT.useState("");

    /* Community browser state */
    const [commList, setCommList] = SP_REACT.useState([]);
    const [commLoading, setCommLoading] = SP_REACT.useState(false);
    const [commFilter, setCommFilter] = SP_REACT.useState("game");
    const [commAppliedId, setCommAppliedId] = SP_REACT.useState("");

    /* Share / Publish state */
    const [pubTitle, setPubTitle] = SP_REACT.useState("");
    const [pubDesc, setPubDesc] = SP_REACT.useState("");
    const [pubScope, setPubScope] = SP_REACT.useState("game");
    const [pubBusy, setPubBusy] = SP_REACT.useState(false);
    const [pubRes, setPubRes] = SP_REACT.useState(null);
    const [impCode, setImpCode] = SP_REACT.useState("");
    const [impMsg, setImpMsg] = SP_REACT.useState("");
    const [ghToken, setGhToken] = SP_REACT.useState("");
    const [apiUrl, setApiUrl] = SP_REACT.useState("");
    const [authMsg, setAuthMsg] = SP_REACT.useState("");

    const refresh = SP_REACT.useCallback(async () => {
        const g = getRunningGame();
        setGame(g);
        try {
            const st = await callBackend(
                "set_game_context",
                g ? g.appid : "",
                g ? g.name : "",
                Boolean(g),
                true,
                g ? g.tags : [],
                detectIsRu(),
                getSteamNick()
            );
            if (st) setState(st);
        } catch {}
    }, []);

    SP_REACT.useEffect(() => {
        refresh();
        const timer = window.setInterval(refresh, 1500);
        return () => {
            window.clearInterval(timer);
            /* Do NOT send qam_open=false on unmount: switching tabs/plugins inside QAM
             * unmounts this panel while QAM is still open; the global watcher owns qam_open! */
        };
    }, [refresh]);

    const loadCommunity = SP_REACT.useCallback(async (force = false) => {
        setCommLoading(true);
        try {
            const res = await callBackend("fetch_community_layouts", Boolean(force));
            if (res?.ok && Array.isArray(res.layouts)) {
                setCommList(res.layouts);
            }
        } catch {}
        setCommLoading(false);
    }, []);

    SP_REACT.useEffect(() => {
        if (tab === "community" && commList.length === 0) {
            setCommFilter(game ? "game" : "all");
            loadCommunity(false);
        }
        if (tab === "share" && state && !apiUrl && state.community_api_url) {
            setApiUrl(state.community_api_url);
        }
    }, [tab]);

    const patchConfig = async (changes) => {
        try {
            const st = await callBackend("update_config", changes);
            if (st) setState(st);
        } catch {}
    };

    const toggleHideCurrent = async (hidden) => {
        if (!game) return;
        const st = await callBackend("set_game_hidden", game.appid, Boolean(hidden), game.name);
        if (st) setState(st);
    };

    const setCurrentGameLayout = async (lay) => {
        if (!game) return;
        const st = await callBackend("set_game_layout", game.appid, lay);
        if (st) setState(st);
    };

    const onOpenEditor = async () => {
        const st = await callBackend("open_editor");
        if (st) setState(st);
        try {
            DFL.Navigation?.CloseSideMenus?.();
            window.SteamUIStore?.WindowStore?.GamepadUIMainWindowInstance?.MenuStore?.CloseSideMenus?.();
        } catch {}
    };

    const onCloseEditor = async () => {
        const st = await callBackend("close_editor");
        if (st) setState(st);
    };

    const onSaveGameProfile = async () => {
        if (!game) return;
        const st = await callBackend("save_game_profile", game.appid, game.name);
        if (st) setState(st);
        setSavedMsg(T.saveGameSaved);
        window.setTimeout(() => setSavedMsg(""), 2500);
    };

    const onResetGameProfile = async () => {
        if (!game) return;
        const st = await callBackend("reset_game_profile", game.appid);
        if (st) setState(st);
    };

    const onDeleteCustom = async (cid) => {
        const st = await callBackend("delete_custom_layout", cid);
        if (st) setState(st);
    };

    const onDownloadCommunity = async (lid) => {
        const res = await callBackend("download_community_layout", lid, game ? game.appid : "");
        if (res?.ok && res.state) {
            setState(res.state);
            setCommAppliedId(lid);
            window.setTimeout(() => setCommAppliedId(""), 2500);
        }
    };

    const onPublish = async () => {
        setPubBusy(true);
        setPubRes(null);
        try {
            const targetAid = pubScope === "game" && game ? game.appid : "0";
            const targetName = pubScope === "game" && game ? game.name : "Universal";
            const res = await callBackend(
                "publish_community_layout",
                pubTitle || (game ? `${game.name} Custom` : "Custom Layout"),
                pubDesc,
                targetAid,
                targetName,
                st.steam_nick || getSteamNick()
            );
            setPubRes(res || { ok: false, error: "No response" });
            if (res?.uploaded) {
                loadCommunity(true);
            }
        } catch (e) {
            setPubRes({ ok: false, error: String(e) });
        }
        setPubBusy(false);
    };

    const onImportCode = async () => {
        if (!impCode.trim()) return;
        const res = await callBackend("import_share_code", impCode.trim(), game ? game.appid : "");
        if (res?.ok) {
            if (res.state) setState(res.state);
            setImpMsg(T.importOk(res.title || "Layout", res.author || ""));
            setImpCode("");
        } else {
            setImpMsg(res?.error || "Error");
        }
    };

    const onSaveAuth = async () => {
        const st2 = await callBackend("set_community_settings", ghToken || "__KEEP__", apiUrl);
        if (st2) setState(st2);
        setGhToken("");
        setAuthMsg(T.authSaved);
        window.setTimeout(() => setAuthMsg(""), 2500);
    };

    const st = state || {
        enabled: true,
        auto_hide_gamepad: true,
        floating_stick: true,
        auto_menu_layout: true,
        layout: "auto",
        effective_layout: "full",
        detected_layout: "full",
        active_game_layout: "",
        has_game_profile: false,
        opacity: 0.62,
        scale: 1.0,
        aim_mode: "stick",
        aim_sensitivity: 1.0,
        trackpad_l_mode: "dpad",
        trackpad_r_mode: "mouse",
        preview: false,
        edit_mode: false,
        hidden_games: {},
        custom_layouts: [],
        steam_nick: getSteamNick() || "Armada Player",
        has_community_token: false,
        community_api_url: "",
        physical_gamepads: 0,
        gamepad_name: "",
        reason: "no_game",
    };

    const badge = formatStatus(st, T);
    const hiddenEntries = Object.entries(st.hidden_games || {});
    const customList = Array.isArray(st.custom_layouts) ? st.custom_layouts : [];
    const isCurrentHidden = Boolean(
        game && st.hidden_games && Object.prototype.hasOwnProperty.call(st.hidden_games, game.appid)
    );

    const customOptions = customList.map((c) => ({
        data: `custom:${c.id}`,
        label: `★ ${c.name}`,
    }));

    const layoutOptions = [
        { data: "auto", label: T.layoutAuto },
        { data: "steamdeck", label: T.layoutSteamDeck },
        { data: "hybrid_fps", label: T.layoutHybridFps },
        { data: "kbd_fps", label: T.layoutKbdFps },
        { data: "kbd_rpg", label: T.layoutKbdRpg },
        { data: "flatout", label: T.layoutFlatout },
        { data: "full", label: T.layoutFull },
        { data: "racing", label: T.layoutRacing },
        { data: "shooter", label: T.layoutShooter },
        { data: "compact", label: T.layoutCompact },
        ...customOptions,
    ];

    const perGameLayoutOptions = [
        { data: "auto", label: T.gameLayoutAuto(shortLayoutName(st.detected_layout || "full", T)) },
        { data: "steamdeck", label: T.layoutSteamDeck },
        { data: "hybrid_fps", label: T.layoutHybridFps },
        { data: "kbd_fps", label: T.layoutKbdFps },
        { data: "kbd_rpg", label: T.layoutKbdRpg },
        { data: "flatout", label: T.layoutFlatout },
        { data: "full", label: T.layoutFull },
        { data: "racing", label: T.layoutRacing },
        { data: "shooter", label: T.layoutShooter },
        { data: "compact", label: T.layoutCompact },
        ...customOptions,
    ];

    const aimModeOptions = [
        { data: "stick", label: T.aimModeStick },
        { data: "mouse", label: T.aimModeMouse },
    ];
    const tpOptions = [
        { data: "dpad", label: T.tpDpad },
        { data: "mouse", label: T.tpMouse },
        { data: "stick_r", label: T.tpStickR },
        { data: "stick_l", label: T.tpStickL },
        { data: "scroll", label: T.tpScroll },
    ];

    const tabs = [
        { id: "controls", label: T.tabControls },
        { id: "tune", label: T.tabTune },
        { id: "community", label: T.tabCommunity },
        { id: "share", label: T.tabShare },
    ];

    /* Group community layouts by game */
    const filteredComm = commList.filter((item) => {
        if (commFilter === "game" && game) {
            return String(item.appid) === String(game.appid);
        }
        return true;
    });
    const groupedComm = [];
    const groupMap = new Map();
    for (const item of filteredComm) {
        const gkey = `${item.appid || "0"}`;
        if (!groupMap.has(gkey)) {
            const gobj = {
                appid: gkey,
                game_name: gkey === "0" ? T.commUniversal : (item.game_name || `App ${gkey}`),
                items: [],
            };
            groupMap.set(gkey, gobj);
            groupedComm.push(gobj);
        }
        groupMap.get(gkey).items.push(item);
    }

    const inputStyle = {
        width: "100%",
        boxSizing: "border-box",
        padding: "7px 10px",
        borderRadius: "6px",
        border: "1px solid rgba(255,255,255,0.16)",
        background: "rgba(15,23,42,0.75)",
        color: "#f8fafc",
        fontSize: "12px",
        marginTop: "4px",
        outline: "none",
    };

    return h(
        SP_REACT.Fragment,
        null,

        /* Compact Status Pill + 4-Tab Bar */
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
                            display: "flex",
                            alignItems: "center",
                            justifyContent: "space-between",
                            gap: "8px",
                            padding: "7px 10px",
                            borderRadius: "7px",
                            border: "1px solid rgba(255,255,255,0.10)",
                            background: "rgba(255,255,255,0.04)",
                            fontSize: "12px",
                            color: "#e2e8f0",
                            marginBottom: "8px",
                        },
                    },
                    h(
                        "div",
                        { style: { display: "flex", alignItems: "center", gap: "8px", minWidth: 0 } },
                        h("span", {
                            style: {
                                width: "8px",
                                height: "8px",
                                borderRadius: "999px",
                                flexShrink: 0,
                                backgroundColor: badge.dot,
                                boxShadow: `0 0 6px ${badge.dot}`,
                            },
                        }),
                        h(
                            "span",
                            {
                                style: {
                                    fontWeight: 500,
                                    whiteSpace: "nowrap",
                                    overflow: "hidden",
                                    textOverflow: "ellipsis",
                                },
                            },
                            badge.text
                        )
                    ),
                    h(
                        "span",
                        {
                            style: {
                                fontSize: "11px",
                                color: "#94a3b8",
                                flexShrink: 0,
                            },
                        },
                        st.steam_nick || ""
                    )
                )
            ),
            h(
                DFL.PanelSectionRow,
                null,
                h(
                    "div",
                    {
                        style: {
                            display: "grid",
                            gridTemplateColumns: "repeat(4, 1fr)",
                            gap: "5px",
                        },
                    },
                    tabs.map((tb) => {
                        const active = tab === tb.id;
                        return h(
                            DFL.DialogButton,
                            {
                                key: tb.id,
                                onClick: () => setTab(tb.id),
                                style: {
                                    minWidth: 0,
                                    padding: "6px 2px",
                                    fontSize: "11px",
                                    fontWeight: active ? 700 : 500,
                                    background: active ? "#1a9fff" : "rgba(255,255,255,0.08)",
                                    color: active ? "#08101d" : "#e2e8f0",
                                },
                            },
                            tb.label
                        );
                    })
                )
            )
        ),

        /* ===================== TAB 1: CONTROLS ===================== */
        tab === "controls"
            ? h(
                  SP_REACT.Fragment,
                  null,
                  h(
                      DFL.PanelSection,
                      { title: T.secCurrentGame },
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.ToggleField, {
                              label: T.hideThisGame,
                              description: game ? T.hideThisGameDesc(game.name, game.appid) : T.noRunningGameDesc,
                              checked: isCurrentHidden,
                              disabled: !game,
                              onChange: toggleHideCurrent,
                          })
                      ),
                      game
                          ? h(
                                DFL.PanelSectionRow,
                                null,
                                h(DFL.DropdownItem, {
                                    label: T.gameLayoutLabel,
                                    rgOptions: perGameLayoutOptions,
                                    selectedOption: st.active_game_layout || "auto",
                                    onChange: (opt) => setCurrentGameLayout(opt.data),
                                })
                            )
                          : null,
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(
                              DFL.ButtonItem,
                              {
                                  layout: "below",
                                  description: T.openEditorDesc,
                                  onClick: st.edit_mode ? onCloseEditor : onOpenEditor,
                              },
                              st.edit_mode ? T.closeEditorBtn : `✎ ${T.openEditorBtn}`
                          )
                      ),
                      game
                          ? h(
                                DFL.PanelSectionRow,
                                null,
                                h(
                                    "div",
                                    { style: { display: "flex", gap: "6px", marginTop: "4px" } },
                                    h(
                                        DFL.DialogButton,
                                        {
                                            onClick: onSaveGameProfile,
                                            style: {
                                                flex: 1,
                                                minWidth: 0,
                                                padding: "7px 6px",
                                                fontSize: "12px",
                                                background: "rgba(52,211,153,0.22)",
                                                color: "#a7f3d0",
                                            },
                                        },
                                        savedMsg || T.saveGameBtn
                                    ),
                                    st.has_game_profile
                                        ? h(
                                              DFL.DialogButton,
                                              {
                                                  onClick: onResetGameProfile,
                                                  style: {
                                                      minWidth: 0,
                                                      padding: "7px 8px",
                                                      fontSize: "11px",
                                                      background: "rgba(255,255,255,0.08)",
                                                      color: "#cbd5e1",
                                                  },
                                              },
                                              "↺"
                                          )
                                        : null
                                )
                            )
                          : null
                  ),
                  h(
                      DFL.PanelSection,
                      { title: T.secGeneral },
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.ToggleField, {
                              label: T.masterEnable,
                              description: T.masterEnableDesc,
                              checked: Boolean(st.enabled),
                              onChange: (val) => patchConfig({ enabled: val }),
                          })
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.ToggleField, {
                              label: T.autoHideGamepad,
                              description:
                                  st.physical_gamepads > 0 && st.gamepad_name
                                      ? T.autoHideGamepadConnected(st.gamepad_name)
                                      : T.autoHideGamepadDesc,
                              checked: Boolean(st.auto_hide_gamepad),
                              onChange: (val) => patchConfig({ auto_hide_gamepad: val }),
                          })
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.ToggleField, {
                              label: T.previewToggle,
                              description: T.previewToggleDesc,
                              checked: Boolean(st.preview),
                              disabled: !st.enabled || Boolean(st.edit_mode),
                              onChange: (val) => patchConfig({ preview: val }),
                          })
                      )
                  ),
                  hiddenEntries.length > 0
                      ? h(
                            DFL.PanelSection,
                            { title: T.secHiddenList },
                            hiddenEntries.map(([appid, name]) =>
                                h(
                                    DFL.PanelSectionRow,
                                    { key: appid },
                                    h(
                                        DFL.ButtonItem,
                                        {
                                            layout: "below",
                                            description: `AppID ${appid}`,
                                            onClick: () => callBackend("set_game_hidden", appid, false, "").then((r) => r && setState(r)),
                                        },
                                        T.restoreBtn(name || `App ${appid}`)
                                    )
                                )
                            )
                        )
                      : null
              )
            : null,

        /* ===================== TAB 2: TUNE ===================== */
        tab === "tune"
            ? h(
                  SP_REACT.Fragment,
                  null,
                  h(
                      DFL.PanelSection,
                      { title: T.secLayout },
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.DropdownItem, {
                              label: T.layoutLabel,
                              rgOptions: layoutOptions,
                              selectedOption: st.layout || "auto",
                              onChange: (opt) => patchConfig({ layout: opt.data }),
                          })
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.SliderField, {
                              label: `${T.opacityLabel}: ${Math.round((st.opacity || 0.62) * 100)}%`,
                              value: Math.round((st.opacity || 0.62) * 100),
                              min: 20,
                              max: 90,
                              step: 5,
                              showValue: false,
                              onChange: (val) => patchConfig({ opacity: val / 100 }),
                          })
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.SliderField, {
                              label: `${T.scaleLabel}: ${Math.round((st.scale || 1.0) * 100)}%`,
                              value: Math.round((st.scale || 1.0) * 100),
                              min: 75,
                              max: 130,
                              step: 5,
                              showValue: false,
                              onChange: (val) => patchConfig({ scale: val / 100 }),
                          })
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.ToggleField, {
                              label: T.floatingStick,
                              description: T.floatingStickDesc,
                              checked: Boolean(st.floating_stick),
                              onChange: (val) => patchConfig({ floating_stick: val }),
                          })
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.ToggleField, {
                              label: T.autoMenuLayout,
                              description: T.autoMenuLayoutDesc,
                              checked: st.auto_menu_layout !== false,
                              onChange: (val) => patchConfig({ auto_menu_layout: val }),
                          })
                      )
                  ),
                  h(
                      DFL.PanelSection,
                      { title: T.secTouchAim },
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.DropdownItem, {
                              label: T.aimModeLabel,
                              rgOptions: aimModeOptions,
                              selectedOption: st.aim_mode || "stick",
                              onChange: (opt) => patchConfig({ aim_mode: opt.data }),
                          })
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.SliderField, {
                              label: `${T.aimSensLabel}: ${Number(st.aim_sensitivity || 1.0).toFixed(2)}×`,
                              value: Math.round(Number(st.aim_sensitivity || 1.0) * 100),
                              min: 30,
                              max: 300,
                              step: 10,
                              showValue: false,
                              onChange: (val) => patchConfig({ aim_sensitivity: val / 100 }),
                          })
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.DropdownItem, {
                              label: T.tpLeftLabel,
                              rgOptions: tpOptions,
                              selectedOption: st.trackpad_l_mode || "dpad",
                              onChange: (opt) => patchConfig({ trackpad_l_mode: opt.data }),
                          })
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.DropdownItem, {
                              label: T.tpRightLabel,
                              rgOptions: tpOptions,
                              selectedOption: st.trackpad_r_mode || "mouse",
                              onChange: (opt) => patchConfig({ trackpad_r_mode: opt.data }),
                          })
                      )
                  ),
                  customList.length > 0
                      ? h(
                            DFL.PanelSection,
                            { title: T.secCustomList },
                            customList.map((cl) =>
                                h(
                                    DFL.PanelSectionRow,
                                    { key: cl.id },
                                    h(
                                        "div",
                                        {
                                            style: {
                                                background: "rgba(255,255,255,0.04)",
                                                border: "1px solid rgba(255,255,255,0.09)",
                                                borderRadius: "7px",
                                                padding: "8px 10px",
                                                display: "flex",
                                                flexDirection: "column",
                                                gap: "6px",
                                            },
                                        },
                                        h(
                                            "div",
                                            { style: { fontSize: "12px", fontWeight: 600, color: "#f8fafc" } },
                                            cl.name
                                        ),
                                        h(
                                            "div",
                                            { style: { fontSize: "11px", color: "#94a3b8" } },
                                            `${T.commCtrls(cl.control_count || 0)}${cl.author ? ` · ${T.commAuthor(cl.author)}` : ""}`
                                        ),
                                        h(
                                            "div",
                                            { style: { display: "flex", gap: "6px" } },
                                            h(
                                                DFL.DialogButton,
                                                {
                                                    onClick: () =>
                                                        game
                                                            ? setCurrentGameLayout(`custom:${cl.id}`)
                                                            : patchConfig({ layout: `custom:${cl.id}` }),
                                                    style: { flex: 1, minWidth: 0, padding: "5px", fontSize: "11px" },
                                                },
                                                T.applyBtn
                                            ),
                                            h(
                                                DFL.DialogButton,
                                                {
                                                    onClick: () => onDeleteCustom(cl.id),
                                                    style: {
                                                        minWidth: 0,
                                                        padding: "5px 10px",
                                                        fontSize: "11px",
                                                        background: "rgba(239,68,68,0.22)",
                                                        color: "#fecaca",
                                                    },
                                                },
                                                T.deleteBtn
                                            )
                                        )
                                    )
                                )
                            )
                        )
                      : null
              )
            : null,

        /* ===================== TAB 3: COMMUNITY ===================== */
        tab === "community"
            ? h(
                  SP_REACT.Fragment,
                  null,
                  h(
                      DFL.PanelSection,
                      null,
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(
                              "div",
                              { style: { display: "grid", gridTemplateColumns: "1fr 1fr auto", gap: "5px" } },
                              h(
                                  DFL.DialogButton,
                                  {
                                      disabled: !game,
                                      onClick: () => setCommFilter("game"),
                                      style: {
                                          minWidth: 0,
                                          padding: "6px 4px",
                                          fontSize: "11px",
                                          background: commFilter === "game" ? "#1a9fff" : "rgba(255,255,255,0.08)",
                                          color: commFilter === "game" ? "#08101d" : "#e2e8f0",
                                      },
                                  },
                                  T.commFilterThis
                              ),
                              h(
                                  DFL.DialogButton,
                                  {
                                      onClick: () => setCommFilter("all"),
                                      style: {
                                          minWidth: 0,
                                          padding: "6px 4px",
                                          fontSize: "11px",
                                          background: commFilter === "all" ? "#1a9fff" : "rgba(255,255,255,0.08)",
                                          color: commFilter === "all" ? "#08101d" : "#e2e8f0",
                                      },
                                  },
                                  T.commFilterAll
                              ),
                              h(
                                  DFL.DialogButton,
                                  {
                                      onClick: () => loadCommunity(true),
                                      style: { minWidth: 0, padding: "6px 10px", fontSize: "11px" },
                                  },
                                  "↻"
                              )
                          )
                      )
                  ),
                  commLoading
                      ? h(
                            DFL.PanelSection,
                            null,
                            h(
                                DFL.PanelSectionRow,
                                null,
                                h("div", { style: { fontSize: "12px", color: "#94a3b8", padding: "8px 0" } }, T.commLoading)
                            )
                        )
                      : groupedComm.length === 0
                      ? h(
                            DFL.PanelSection,
                            null,
                            h(
                                DFL.PanelSectionRow,
                                null,
                                h(
                                    "div",
                                    { style: { fontSize: "12px", color: "#94a3b8", padding: "8px 0", lineHeight: 1.4 } },
                                    commFilter === "game" ? T.commEmptyGame : T.commEmptyAll
                                )
                            )
                        )
                      : groupedComm.map((grp) =>
                            h(
                                DFL.PanelSection,
                                {
                                    key: grp.appid,
                                    title: grp.appid === "0" ? grp.game_name : `${grp.game_name} (${grp.appid})`,
                                },
                                grp.items.map((item) =>
                                    h(
                                        DFL.PanelSectionRow,
                                        { key: item.id },
                                        h(
                                            "div",
                                            {
                                                style: {
                                                    background: "rgba(255,255,255,0.04)",
                                                    border: "1px solid rgba(255,255,255,0.09)",
                                                    borderRadius: "8px",
                                                    padding: "8px 10px",
                                                    display: "flex",
                                                    flexDirection: "column",
                                                    gap: "5px",
                                                },
                                            },
                                            h(
                                                "div",
                                                { style: { display: "flex", justifyContent: "space-between", gap: "6px", alignItems: "center" } },
                                                h("span", { style: { fontSize: "12px", fontWeight: 600, color: "#f8fafc" } }, item.title),
                                                item.votes > 0
                                                    ? h("span", { style: { fontSize: "11px", color: "#34d399", flexShrink: 0 } }, `▲ ${item.votes}`)
                                                    : null
                                            ),
                                            h(
                                                "div",
                                                { style: { fontSize: "11px", color: "#38bdf8" } },
                                                `${T.commAuthor(item.author)} · ${shortLayoutName(item.base_preset, T)} · ${T.commCtrls(item.control_count || 0)}`
                                            ),
                                            item.description
                                                ? h("div", { style: { fontSize: "11px", color: "#cbd5e1", lineHeight: 1.35 } }, item.description)
                                                : null,
                                            h(
                                                DFL.DialogButton,
                                                {
                                                    onClick: () => onDownloadCommunity(item.id),
                                                    style: {
                                                        marginTop: "2px",
                                                        padding: "6px 8px",
                                                        fontSize: "12px",
                                                        background: commAppliedId === item.id ? "rgba(52,211,153,0.28)" : "rgba(26,159,255,0.22)",
                                                        color: commAppliedId === item.id ? "#a7f3d0" : "#bae6fd",
                                                    },
                                                },
                                                commAppliedId === item.id ? T.commApplied : `⬇ ${T.commDownload}`
                                            )
                                        )
                                    )
                                )
                            )
                        )
              )
            : null,

        /* ===================== TAB 4: SHARE / PUBLISH ===================== */
        tab === "share"
            ? h(
                  SP_REACT.Fragment,
                  null,
                  h(
                      DFL.PanelSection,
                      { title: T.secPublish },
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(
                              "div",
                              { style: { fontSize: "12px", color: "#cbd5e1", marginBottom: "4px" } },
                              `${T.shareNickLabel}: `,
                              h("strong", { style: { color: "#38bdf8" } }, st.steam_nick || getSteamNick() || "Armada Player")
                          )
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(DFL.DropdownItem, {
                              label: T.shareScopeLabel,
                              rgOptions: [
                                  ...(game ? [{ data: "game", label: T.shareScopeGame(game.name, game.appid) }] : []),
                                  { data: "universal", label: T.shareScopeUniversal },
                              ],
                              selectedOption: game ? pubScope : "universal",
                              onChange: (opt) => setPubScope(opt.data),
                          })
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(
                              "div",
                              { style: { width: "100%" } },
                              h("div", { style: { fontSize: "11px", color: "#94a3b8" } }, T.shareTitleLabel),
                              h("input", {
                                  type: "text",
                                  value: pubTitle,
                                  placeholder: T.shareTitlePlaceholder,
                                  onChange: (e) => setPubTitle(e.target.value),
                                  style: inputStyle,
                              })
                          )
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(
                              "div",
                              { style: { width: "100%" } },
                              h("div", { style: { fontSize: "11px", color: "#94a3b8" } }, T.shareDescLabel),
                              h("input", {
                                  type: "text",
                                  value: pubDesc,
                                  placeholder: T.shareDescPlaceholder,
                                  onChange: (e) => setPubDesc(e.target.value),
                                  style: inputStyle,
                              })
                          )
                      ),
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(
                              DFL.DialogButton,
                              {
                                  disabled: pubBusy,
                                  onClick: onPublish,
                                  style: {
                                      width: "100%",
                                      padding: "8px",
                                      fontSize: "12px",
                                      fontWeight: 600,
                                      background: "#1a9fff",
                                      color: "#08101d",
                                  },
                              },
                              pubBusy ? T.publishingBtn : `⬆ ${T.publishBtn}`
                          )
                      ),
                      pubRes
                          ? h(
                                DFL.PanelSectionRow,
                                null,
                                h(
                                    "div",
                                    {
                                        style: {
                                            background: "rgba(255,255,255,0.05)",
                                            borderRadius: "7px",
                                            padding: "8px 10px",
                                            fontSize: "11px",
                                            color: pubRes.ok ? "#a7f3d0" : "#fca5a5",
                                            lineHeight: 1.4,
                                            display: "flex",
                                            flexDirection: "column",
                                            gap: "6px",
                                        },
                                    },
                                    h(
                                        "div",
                                        null,
                                        pubRes.error
                                            ? pubRes.error
                                            : pubRes.uploaded
                                            ? T.publishSuccessDirect
                                            : T.publishBrowserHint
                                    ),
                                    pubRes.submit_url && !pubRes.uploaded
                                        ? h(
                                              DFL.DialogButton,
                                              {
                                                  onClick: () => openExternalUrl(pubRes.submit_url),
                                                  style: { padding: "6px", fontSize: "11px" },
                                              },
                                              T.openBrowserBtn
                                          )
                                        : null,
                                    pubRes.share_code
                                        ? h(
                                              "div",
                                              null,
                                              h("div", { style: { color: "#94a3b8", marginBottom: "2px" } }, T.copyCodeBtn),
                                              h("input", {
                                                  type: "text",
                                                  readOnly: true,
                                                  value: pubRes.share_code,
                                                  onFocus: (e) => e.target.select(),
                                                  style: { ...inputStyle, fontFamily: "monospace", fontSize: "10px" },
                                              })
                                          )
                                        : null
                                )
                            )
                          : null
                  ),
                  h(
                      DFL.PanelSection,
                      { title: T.secImport },
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(
                              "div",
                              { style: { width: "100%", display: "flex", flexDirection: "column", gap: "6px" } },
                              h("input", {
                                  type: "text",
                                  value: impCode,
                                  placeholder: T.importPlaceholder,
                                  onChange: (e) => setImpCode(e.target.value),
                                  style: inputStyle,
                              }),
                              h(
                                  DFL.DialogButton,
                                  { onClick: onImportCode, style: { padding: "7px", fontSize: "12px" } },
                                  T.importBtn
                              ),
                              impMsg ? h("div", { style: { fontSize: "11px", color: "#a7f3d0" } }, impMsg) : null
                          )
                      )
                  ),
                  h(
                      DFL.PanelSection,
                      { title: T.secAuth },
                      h(
                          DFL.PanelSectionRow,
                          null,
                          h(
                              "div",
                              { style: { width: "100%", display: "flex", flexDirection: "column", gap: "6px" } },
                              st.has_community_token
                                  ? h("div", { style: { fontSize: "11px", color: "#34d399" } }, `✓ ${T.authConfigured}`)
                                  : null,
                              h("div", { style: { fontSize: "11px", color: "#94a3b8" } }, T.tokenLabel),
                              h("input", {
                                  type: "password",
                                  value: ghToken,
                                  placeholder: "github_pat_...",
                                  onChange: (e) => setGhToken(e.target.value),
                                  style: inputStyle,
                              }),
                              h("div", { style: { fontSize: "11px", color: "#94a3b8" } }, T.apiUrlLabel),
                              h("input", {
                                  type: "text",
                                  value: apiUrl,
                                  placeholder: "https://...",
                                  onChange: (e) => setApiUrl(e.target.value),
                                  style: inputStyle,
                              }),
                              h(
                                  DFL.DialogButton,
                                  { onClick: onSaveAuth, style: { padding: "6px", fontSize: "11px" } },
                                  authMsg || T.saveAuthBtn
                              )
                          )
                      )
                  )
              )
            : null
    );
}

const GamepadIcon = () =>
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
        h("rect", { x: "2", y: "6", width: "20", height: "12", rx: "4" }),
        h("path", { d: "M6 12h4" }),
        h("path", { d: "M8 10v4" }),
        h("circle", { cx: "15.5", cy: "11", r: "0.9", fill: "currentColor" }),
        h("circle", { cx: "18", cy: "13", r: "0.9", fill: "currentColor" })
    );

const index = definePlugin(() => {
    let lastKey = "";
    const detectSteamMenuOpen = () => {
        try {
            const ms = window.SteamUIStore?.WindowStore?.GamepadUIMainWindowInstance?.MenuStore;
            if (ms) {
                if (ms.m_eOpenSideMenu && ms.m_eOpenSideMenu !== 0) return true;
                if (typeof ms.IsSideMenuVisible === "function" && (ms.IsSideMenuVisible(1) || ms.IsSideMenuVisible(2))) {
                    return true;
                }
            }
        } catch {}
        return false;
    };

    const syncRunningGame = () => {
        const g = getRunningGame();
        const isRu = detectIsRu();
        const nick = getSteamNick();
        const menuOpen = detectSteamMenuOpen();
        const key = `${isRu ? 1 : 0}|${menuOpen ? 1 : 0}|${nick}|${g ? `${g.appid}:${g.name}:${(g.tags || []).join(",")}` : ""}`;
        if (key === lastKey) return;
        lastKey = key;
        callBackend(
            "set_game_context",
            g ? g.appid : "",
            g ? g.name : "",
            Boolean(g),
            menuOpen,
            g ? g.tags : [],
            isRu,
            nick
        ).catch(() => {});
    };

    syncRunningGame();
    const watcher = window.setInterval(syncRunningGame, 150);

    return {
        name: manifest.name,
        titleView: h(TouchControlsTitle),
        content: h(TouchControlsPanel),
        icon: h(GamepadIcon),
        onDismount() {
            window.clearInterval(watcher);
        },
    };
});

export { index as default };
