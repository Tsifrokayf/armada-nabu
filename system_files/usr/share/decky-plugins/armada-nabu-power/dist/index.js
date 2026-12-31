const manifest = { name: "Nabu Power" };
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
    title: "Питание и Температуры",
    stBypassHw: "Обходная зарядка активна (HW)",
    stBypassAuto: "Авто-обход активен в игре",
    stBypassWait: "Обход включён (подключите USB-C)",
    stLimitHold: (l) => `Лимит ${l}% · питание от сети`,
    stCharging: (w) => w > 0 ? `Зарядка · ${w.toFixed(1)} Вт` : "Зарядка",
    stBattery: "Питание от батареи",
    lblBattery: "Батарея",
    lblUsb: "Вход USB-C",
    lblGpu: "GPU Adreno",
    lblCpu: "CPU SM8150",
    usbOff: "Не подключён",
    usbBypass: (v, icl) => `${v.toFixed(1)} В · обход (ICL ${icl.toFixed(1)} А)`,
    usbLive: (v, a, w) => w > 0 ? `${w.toFixed(1)} Вт · ${v.toFixed(1)} В` : `${v.toFixed(1)} В · ${a.toFixed(2)} А`,
    gpuThrottle: (cur, max) => `троттлинг ${cur}/${max}`,
    secBypass: "Обходная зарядка (Bypass)",
    manualBypass: "Обходная зарядка",
    manualBypassDesc: "Питает систему напрямую от USB-C без заряда батареи (PM8150B HW hold, авто-защита ниже 21%)",
    autoBypass: "Авто-обход в играх",
    autoBypassDesc: "Включать обходную зарядку автоматически при запуске игр (если заряд ≥ 25% и подключён кабель)",
    weakUsbNote: "Подключён слабый порт (<10 Вт): при высокой нагрузке батарея слегка помогает питанию.",
    secThermal: "Термолимиты GPU / CPU",
    presetCool: "Тихий",
    presetBal: "Баланс",
    presetStock: "Сток",
    presetMax: "Макс",
    gpuLimitLbl: (c) => `Лимит температуры GPU: ${c}°C`,
    gpuLimitDesc: (c, cur) => `Снижение частот Adreno 640 с ${c}°C (горячий ${Math.min(c + 3, 95)}°C) · сейчас ${cur}°C`,
    cpuLimitLbl: (c) => `Лимит температуры CPU: ${c}°C`,
    cpuLimitDesc: (c, cur) => `Снижение частот Kryo 485 с ${c}°C (2-я ступень ${Math.min(c + 5, 98)}°C) · сейчас ${cur}°C`,
    secLimit: "Ограничение заряда",
    limitSlider: "Макс. уровень заряда",
    limitOff: "Выкл (100%)",
    limitDesc: (l) => l >= 100
        ? "Зарядка до 100% без ограничений"
        : `Остановка заряда на ${l}% с переходом в обход (дозаряд ниже ${Math.max(20, l - 5)}%)`,
    btnOff: "100%",
    unitW: "Вт",
    unitV: "В",
    unitMhz: "МГц",
};

const STRINGS_EN = {
    title: "Power & Thermals",
    stBypassHw: "Hardware Bypass Active",
    stBypassAuto: "Auto-Bypass Active (In Game)",
    stBypassWait: "Bypass Armed (Plug USB-C)",
    stLimitHold: (l) => `Limit ${l}% · Bypass Hold`,
    stCharging: (w) => w > 0 ? `Charging · ${w.toFixed(1)} W` : "Charging",
    stBattery: "On Battery",
    lblBattery: "Battery",
    lblUsb: "USB-C Input",
    lblGpu: "Adreno GPU",
    lblCpu: "SM8150 CPU",
    usbOff: "Unplugged",
    usbBypass: (v, icl) => `${v.toFixed(1)} V · Bypass (ICL ${icl.toFixed(1)} A)`,
    usbLive: (v, a, w) => w > 0 ? `${w.toFixed(1)} W · ${v.toFixed(1)} V` : `${v.toFixed(1)} V · ${a.toFixed(2)} A`,
    gpuThrottle: (cur, max) => `throttle ${cur}/${max}`,
    secBypass: "Bypass Charging",
    manualBypass: "Hardware Bypass Charging",
    manualBypassDesc: "Powers the tablet directly from USB-C without charging the cell (PM8150B HW hold, safety floor 21%)",
    autoBypass: "Auto-Bypass in Games",
    autoBypassDesc: "Automatically engage hardware bypass while any game is running (when plugged in and SOC ≥ 25%)",
    weakUsbNote: "Low-power USB port (<10 W): battery supplements peak gaming draw.",
    secThermal: "GPU / CPU Thermal Limits",
    presetCool: "Cool",
    presetBal: "Balanced",
    presetStock: "Stock",
    presetMax: "Max",
    gpuLimitLbl: (c) => `GPU Thermal Limit: ${c}°C`,
    gpuLimitDesc: (c, cur) => `Throttles Adreno 640 at ${c}°C (hot ${Math.min(c + 3, 95)}°C) · now ${cur}°C`,
    cpuLimitLbl: (c) => `CPU Thermal Limit: ${c}°C`,
    cpuLimitDesc: (c, cur) => `Throttles Kryo 485 at ${c}°C (stage 2 ${Math.min(c + 5, 98)}°C) · now ${cur}°C`,
    secLimit: "Battery Charge Limit",
    limitSlider: "Maximum Charge Level",
    limitOff: "Off (100%)",
    limitDesc: (l) => l >= 100
        ? "Charges normally to 100%"
        : `Holds in bypass at ${l}% (restarts below ${Math.max(20, l - 5)}%)`,
    btnOff: "100%",
    unitW: "W",
    unitV: "V",
    unitMhz: "MHz",
};

function getStrings() {
    return detectIsRu() ? STRINGS_RU : STRINGS_EN;
}

function getRunningGame() {
    try {
        const running = DFL.Router?.MainRunningApp ?? window.Router?.MainRunningApp;
        if (!running?.appid) return null;
        const appid = String(running.appid);
        const name = running.display_name || running.displayName || `App ${appid}`;
        return { appid, name };
    } catch {
        return null;
    }
}

function resolveBanner(st, T) {
    const t = T || getStrings();
    if (!st) return { text: "...", dot: "#64748b" };
    const usbOn = Boolean(st.usb?.online);
    const hw = Boolean(st.hw_bypass_active);
    if (st.effective_mode === "manual_bypass") {
        return usbOn && hw
            ? { text: t.stBypassHw, dot: "#34d399" }
            : { text: t.stBypassWait, dot: "#38bdf8" };
    }
    if (st.effective_mode === "auto_bypass") {
        return usbOn && hw
            ? { text: t.stBypassAuto, dot: "#34d399" }
            : { text: t.stBypassWait, dot: "#38bdf8" };
    }
    if (st.effective_mode === "charge_limit" && usbOn && hw) {
        return { text: t.stLimitHold(st.charge_limit), dot: "#fbbf24" };
    }
    if (usbOn) {
        return { text: t.stCharging(Number(st.usb?.power_w || 0)), dot: "#60a5fa" };
    }
    return { text: t.stBattery, dot: "#94a3b8" };
}

const h = SP_REACT.createElement;

function NabuPowerTitle() {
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
                padding: "8px 10px",
                display: "flex",
                flexDirection: "column",
                gap: "2px",
                minWidth: 0,
            },
        },
        h("div", { style: { fontSize: "11px", color: "#94a3b8", letterSpacing: "0.02em" } }, label),
        h(
            "div",
            {
                style: {
                    fontSize: "14px",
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
                    fontSize: "11px",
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

function NabuPowerPanel() {
    const T = getStrings();
    const [st, setSt] = SP_REACT.useState(null);
    const [busy, setBusy] = SP_REACT.useState(false);

    const refresh = SP_REACT.useCallback(async () => {
        try {
            const g = getRunningGame();
            const res = await callBackend(
                "set_game_context",
                Boolean(g),
                g ? g.appid : "",
                g ? g.name : ""
            );
            if (res) setSt(res);
        } catch {}
    }, []);

    SP_REACT.useEffect(() => {
        refresh();
        const id = window.setInterval(refresh, 2000);
        return () => window.clearInterval(id);
    }, [refresh]);

    const onToggleBypass = async (val) => {
        setBusy(true);
        try {
            const res = await callBackend("set_manual_bypass", Boolean(val));
            if (res) setSt(res);
        } finally {
            setBusy(false);
        }
    };

    const onToggleAuto = async (val) => {
        setBusy(true);
        try {
            const res = await callBackend("set_auto_bypass", Boolean(val));
            if (res) setSt(res);
        } finally {
            setBusy(false);
        }
    };

    const onSetLimit = async (lim) => {
        setBusy(true);
        try {
            const res = await callBackend("set_charge_limit", Number(lim));
            if (res) setSt(res);
        } finally {
            setBusy(false);
        }
    };

    const onSetGpuTemp = async (tempC) => {
        setBusy(true);
        try {
            const res = await callBackend("set_gpu_temp_limit", Number(tempC));
            if (res) setSt(res);
        } finally {
            setBusy(false);
        }
    };

    const onSetCpuTemp = async (tempC) => {
        setBusy(true);
        try {
            const res = await callBackend("set_cpu_temp_limit", Number(tempC));
            if (res) setSt(res);
        } finally {
            setBusy(false);
        }
    };

    const onSetThermalPreset = async (gpuC, cpuC) => {
        setBusy(true);
        try {
            const res = await callBackend("set_thermal_preset", Number(gpuC), Number(cpuC));
            if (res) setSt(res);
        } finally {
            setBusy(false);
        }
    };

    const banner = resolveBanner(st, T);
    const bat = st?.battery || {};
    const usb = st?.usb || {};
    const soc = st?.soc || {};
    const limit = Number(st?.charge_limit ?? 100);
    const gpuLimit = Number(st?.gpu_temp_limit_c ?? soc.gpu_limit_c ?? 87);
    const cpuLimit = Number(st?.cpu_temp_limit_c ?? soc.cpu_limit_c ?? 90);

    const batColor = (bat.temp_c || 0) >= 44 ? "#fbbf24" : "#f8fafc";
    const gpuColor = (soc.gpu_temp_c || 0) >= gpuLimit - 1 ? "#fbbf24" : "#f8fafc";
    const cpuColor = (soc.cpu_temp_c || 0) >= cpuLimit - 1 ? "#fbbf24" : "#f8fafc";

    const batW = Number(bat.power_w || 0);
    const batWStr = `${batW >= 0 ? "+" : ""}${batW.toFixed(1)} ${T.unitW}`;

    const usbPrimary = !usb.online
        ? T.usbOff
        : st?.hw_bypass_active
        ? T.usbBypass(Number(usb.voltage_v || 5), Number(usb.icl_a || 0))
        : T.usbLive(Number(usb.voltage_v || 0), Number(usb.current_a || 0), Number(usb.power_w || 0));
    const usbSub = !usb.online
        ? "—"
        : `${usb.protocol || "USB-C"} · ICL ${Number(usb.icl_a || 0).toFixed(1)} A`;

    const gpuSub = (soc.gpu_cdev_cur || 0) > 0
        ? T.gpuThrottle(soc.gpu_cdev_cur, soc.gpu_cdev_max || 6)
        : `${soc.gpu_gov || "—"} · ≤${gpuLimit}°C`;

    const weakUsb = Boolean(
        usb.online && st?.hw_bypass_active && Number(usb.icl_a || 0) <= 1.6 && Number(bat.power_w || 0) < -0.5
    );

    const chargePresets = [80, 85, 90, 100];
    const thermalPresets = [
        { label: T.presetCool, gpu: 75, cpu: 80 },
        { label: T.presetBal, gpu: 82, cpu: 85 },
        { label: T.presetStock, gpu: 87, cpu: 90 },
        { label: T.presetMax, gpu: 90, cpu: 95 },
    ];

    return h(
        "div",
        { style: { display: "flex", flexDirection: "column", gap: "4px" } },

        /* Status pill + live 2x2 telemetry */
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
                            gap: "8px",
                            padding: "6px 10px",
                            borderRadius: "8px",
                            background: "rgba(255,255,255,0.06)",
                            marginBottom: "8px",
                        },
                    },
                    h("span", {
                        style: {
                            width: "9px",
                            height: "9px",
                            borderRadius: "50%",
                            background: banner.dot,
                            flexShrink: 0,
                            boxShadow: `0 0 8px ${banner.dot}`,
                        },
                    }),
                    h("span", { style: { fontSize: "13px", fontWeight: 600, color: "#f8fafc" } }, banner.text)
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
                            gridTemplateColumns: "1fr 1fr",
                            gap: "6px",
                        },
                    },
                    h(MetricTile, {
                        label: T.lblBattery,
                        primary: `${bat.capacity ?? "—"}% · ${bat.temp_c ?? "—"}°C`,
                        secondary: `${batWStr} · ${bat.voltage_v ?? "—"} ${T.unitV}`,
                        accent: batColor,
                    }),
                    h(MetricTile, {
                        label: T.lblUsb,
                        primary: usbPrimary,
                        secondary: usbSub,
                    }),
                    h(MetricTile, {
                        label: T.lblGpu,
                        primary: `${soc.gpu_temp_c ?? "—"}°C · ${soc.gpu_mhz ?? "—"} ${T.unitMhz}`,
                        secondary: gpuSub,
                        accent: gpuColor,
                    }),
                    h(MetricTile, {
                        label: T.lblCpu,
                        primary: `${soc.cpu_temp_c ?? "—"}°C / ${cpuLimit}°`,
                        secondary: `PMIC ${soc.pmic_temp_c ?? "—"}°C`,
                        accent: cpuColor,
                    })
                )
            ),
            weakUsb
                ? h(
                      DFL.PanelSectionRow,
                      null,
                      h(
                          "div",
                          {
                              style: {
                                  fontSize: "11px",
                                  color: "#fbbf24",
                                  paddingTop: "6px",
                                  lineHeight: 1.35,
                              },
                          },
                          T.weakUsbNote
                      )
                  )
                : null
        ),

        /* Hardware Bypass Charging toggles */
        h(
            DFL.PanelSection,
            { title: T.secBypass },
            h(
                DFL.PanelSectionRow,
                null,
                h(DFL.ToggleField, {
                    label: T.manualBypass,
                    description: T.manualBypassDesc,
                    checked: Boolean(st?.manual_bypass),
                    disabled: busy,
                    onChange: onToggleBypass,
                })
            ),
            h(
                DFL.PanelSectionRow,
                null,
                h(DFL.ToggleField, {
                    label: T.autoBypass,
                    description: T.autoBypassDesc,
                    checked: Boolean(st?.auto_bypass_in_games),
                    disabled: busy,
                    onChange: onToggleAuto,
                })
            )
        ),

        /* GPU / CPU Manual Thermal Limits */
        h(
            DFL.PanelSection,
            { title: T.secThermal },
            h(
                DFL.PanelSectionRow,
                null,
                h(
                    "div",
                    {
                        style: {
                            display: "grid",
                            gridTemplateColumns: "repeat(4, 1fr)",
                            gap: "6px",
                            marginBottom: "6px",
                        },
                    },
                    thermalPresets.map((p) => {
                        const active = gpuLimit === p.gpu && cpuLimit === p.cpu;
                        return h(
                            DFL.DialogButton,
                            {
                                key: p.label,
                                onClick: () => onSetThermalPreset(p.gpu, p.cpu),
                                style: {
                                    minWidth: 0,
                                    padding: "6px 2px",
                                    fontSize: "11px",
                                    lineHeight: 1.2,
                                    fontWeight: active ? 700 : 500,
                                    background: active ? "#1a9fff" : "rgba(255,255,255,0.08)",
                                    color: active ? "#0b1220" : "#e2e8f0",
                                },
                            },
                            h(
                                "div",
                                { style: { display: "flex", flexDirection: "column", alignItems: "center" } },
                                h("span", null, p.label),
                                h("span", { style: { fontSize: "10px", opacity: active ? 0.85 : 0.7 } }, `${p.gpu}/${p.cpu}°`)
                            )
                        );
                    })
                )
            ),
            h(
                DFL.PanelSectionRow,
                null,
                h(DFL.SliderField, {
                    label: T.gpuLimitLbl(gpuLimit),
                    description: T.gpuLimitDesc(gpuLimit, soc.gpu_temp_c ?? "—"),
                    value: gpuLimit,
                    min: 65,
                    max: 92,
                    step: 1,
                    showValue: false,
                    disabled: busy,
                    onChange: onSetGpuTemp,
                })
            ),
            h(
                DFL.PanelSectionRow,
                null,
                h(DFL.SliderField, {
                    label: T.cpuLimitLbl(cpuLimit),
                    description: T.cpuLimitDesc(cpuLimit, soc.cpu_temp_c ?? "—"),
                    value: cpuLimit,
                    min: 65,
                    max: 95,
                    step: 1,
                    showValue: false,
                    disabled: busy,
                    onChange: onSetCpuTemp,
                })
            )
        ),

        /* Battery Charge Limit */
        h(
            DFL.PanelSection,
            { title: T.secLimit },
            h(
                DFL.PanelSectionRow,
                null,
                h(DFL.SliderField, {
                    label: `${T.limitSlider}: ${limit >= 100 ? T.limitOff : `${limit}%`}`,
                    description: T.limitDesc(limit),
                    value: limit,
                    min: 55,
                    max: 100,
                    step: 5,
                    showValue: false,
                    disabled: busy,
                    onChange: onSetLimit,
                })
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
                            gap: "6px",
                            marginTop: "4px",
                        },
                    },
                    chargePresets.map((p) => {
                        const active = limit === p;
                        return h(
                            DFL.DialogButton,
                            {
                                key: p,
                                onClick: () => onSetLimit(p),
                                style: {
                                    minWidth: 0,
                                    padding: "6px 4px",
                                    fontSize: "12px",
                                    fontWeight: active ? 700 : 500,
                                    background: active ? "#1a9fff" : "rgba(255,255,255,0.08)",
                                    color: active ? "#0b1220" : "#e2e8f0",
                                },
                            },
                            p === 100 ? T.btnOff : `${p}%`
                        );
                    })
                )
            )
        )
    );
}

const BoltIcon = () =>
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
        h("path", { d: "M13 2L3 14h9l-1 8 10-12h-9l1-8z" })
    );

const index = definePlugin(() => {
    let lastKey = "";
    const syncGame = () => {
        const g = getRunningGame();
        const key = g ? `${g.appid}:${g.name}` : "";
        if (key === lastKey) return;
        lastKey = key;
        callBackend("set_game_context", Boolean(g), g ? g.appid : "", g ? g.name : "").catch(() => {});
    };

    syncGame();
    const watcher = window.setInterval(syncGame, 1500);

    return {
        name: manifest.name,
        titleView: h(NabuPowerTitle),
        content: h(NabuPowerPanel),
        icon: h(BoltIcon),
        onDismount() {
            window.clearInterval(watcher);
        },
    };
});

export { index as default };
