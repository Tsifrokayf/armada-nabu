"""
Nabu Power — Decky Loader Backend (root)

Hardware SMB5 bypass charging, automatic bypass in games, battery charge limit
with 5% hysteresis, manual GPU/CPU hardware thermal trip-point controls, and
live battery/USB/SoC telemetry for Xiaomi Pad 5 (nabu).

- Bypass charging uses mainline Linux 7.4 qcom-bms charge_control_{start,end}_threshold
  -> qcom_smb5 smb_set_charge_hold(true), clearing PM8150B CHARGING_ENABLE_CMD
  (0x1042 bit 0 = 0), placing LN8000 2:1 pump in standby, and powering the
  system directly from USBIN -> VPH_PWR (auto safety cutoff below 21% SOC / 3.2V).
- Thermal limits write directly to mainline Linux 7.4 writable thermal trip
  points (/sys/class/thermal/thermal_zone*/trip_point_{0,1}_temp) for
  gpu-top-thermal (devfreq-2c00000.gpu) and all 12 CPU thermal zones
  (cpufreq-cpu0/4/7), never modifying the 110°C critical trip point.
"""

import asyncio
import json
import os
import re
import time
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

BAT_PSY = Path("/sys/class/power_supply/qcom-battery")
USB_PSY = Path("/sys/class/power_supply/qcom-usb")
PSY_ROOT = Path("/sys/class/power_supply")
GPU_DEVFREQ = Path("/sys/class/devfreq/2c00000.gpu")
THERMAL_ROOT = Path("/sys/class/thermal")
REGMAP_PM8150B = Path("/sys/kernel/debug/regmap/0-02/registers")
ARMADA_PERF_STATE = Path("/run/armada-perf-state")

CONFIG_DIR = Path("/var/lib/nabu-power")
CONFIG_PATH = CONFIG_DIR / "config.json"

BYPASS_END_SOC = 21
AUTO_BYPASS_MIN_SOC = 25
AUTO_BYPASS_EXIT_DELAY_S = 10.0

GPU_TEMP_MIN_C = 65
GPU_TEMP_MAX_C = 92
GPU_TEMP_DEFAULT_C = 87

CPU_TEMP_MIN_C = 65
CPU_TEMP_MAX_C = 95
CPU_TEMP_DEFAULT_C = 90

CPU_TZ_RE = re.compile(r"^cpu[0-7](?:-(?:top|bottom))?-thermal$")

DEFAULT_CONFIG: Dict[str, Any] = {
    "manual_bypass": False,
    "auto_bypass_in_games": False,
    "charge_limit": 100,  # 100 = disabled, 55..95 = active charge limit
    "gpu_temp_limit_c": GPU_TEMP_DEFAULT_C,
    "cpu_temp_limit_c": CPU_TEMP_DEFAULT_C,
}


def _read_text(path: Path, default: str = "") -> str:
    try:
        return path.read_text(encoding="utf-8", errors="ignore").strip()
    except OSError:
        return default


def _read_int(path: Path, default: int = 0) -> int:
    s = _read_text(path)
    try:
        return int(s)
    except ValueError:
        return default


def _write_int(path: Path, value: int) -> bool:
    try:
        path.write_text(f"{int(value)}\n", encoding="utf-8")
        return True
    except OSError:
        return False


def _find_tcpm_psy() -> Optional[Path]:
    for p in sorted(PSY_ROOT.glob("tcpm-source-psy-*")):
        if (p / "online").exists():
            return p
    return None


def _read_reg_1042() -> Optional[int]:
    """Read PM8150B CHARGING_ENABLE_CMD (0x1042): 0=bypass hold, 1=charging enabled."""
    try:
        with REGMAP_PM8150B.open("r", encoding="utf-8", errors="ignore") as f:
            for line in f:
                if line.startswith("1042:"):
                    parts = line.split(":", 1)
                    return int(parts[1].strip(), 16)
    except (OSError, ValueError):
        pass
    return None


def _discover_thermal_zones() -> Tuple[Optional[Path], List[Path]]:
    gpu_tz: Optional[Path] = None
    cpu_tzs: List[Path] = []
    try:
        for tz in sorted(THERMAL_ROOT.glob("thermal_zone*")):
            tname = _read_text(tz / "type")
            if tname == "gpu-top-thermal":
                gpu_tz = tz
            elif CPU_TZ_RE.match(tname):
                cpu_tzs.append(tz)
    except OSError:
        pass
    return gpu_tz, cpu_tzs


def _set_zone_trips(tz: Path, trip0_mc: int, trip1_mc: int) -> bool:
    p0 = tz / "trip_point_0_temp"
    p1 = tz / "trip_point_1_temp"
    if not p0.exists():
        return False
    cur1 = _read_int(p1, 100000) if p1.exists() else 110000
    ok = True
    # Keep trip0 < trip1 throughout the transition
    if p1.exists() and trip0_mc >= cur1:
        ok = _write_int(p1, trip1_mc) and ok
        ok = _write_int(p0, trip0_mc) and ok
    else:
        ok = _write_int(p0, trip0_mc) and ok
        if p1.exists():
            ok = _write_int(p1, trip1_mc) and ok
    return ok


def _read_thermals() -> Dict[str, Any]:
    gpu_c = 0.0
    cpu_max_c = 0.0
    pmic_c = 0.0
    gpu_limit_c = GPU_TEMP_DEFAULT_C
    cpu_limit_c = CPU_TEMP_DEFAULT_C
    gpu_cdev_cur = 0
    gpu_cdev_max = 0
    try:
        for tz in THERMAL_ROOT.glob("thermal_zone*"):
            tname = _read_text(tz / "type")
            if not tname:
                continue
            raw = _read_int(tz / "temp", -100000)
            if raw <= -50000:
                continue
            deg = raw / 1000.0
            if tname == "gpu-top-thermal":
                gpu_c = deg
                t0 = _read_int(tz / "trip_point_0_temp", GPU_TEMP_DEFAULT_C * 1000)
                if t0 > 0:
                    gpu_limit_c = round(t0 / 1000.0)
                c0 = tz / "cdev0"
                if c0.exists():
                    gpu_cdev_cur = _read_int(c0 / "cur_state", 0)
                    gpu_cdev_max = _read_int(c0 / "max_state", 0)
            elif CPU_TZ_RE.match(tname):
                if deg > cpu_max_c:
                    cpu_max_c = deg
                if tname == "cpu7-top-thermal":
                    t0 = _read_int(tz / "trip_point_0_temp", CPU_TEMP_DEFAULT_C * 1000)
                    if t0 > 0:
                        cpu_limit_c = round(t0 / 1000.0)
            elif tname == "pm8150l-thermal":
                pmic_c = deg
    except OSError:
        pass
    return {
        "gpu_temp_c": round(gpu_c, 1),
        "cpu_temp_c": round(cpu_max_c, 1),
        "pmic_temp_c": round(pmic_c, 1),
        "gpu_limit_c": int(gpu_limit_c),
        "cpu_limit_c": int(cpu_limit_c),
        "gpu_cdev_cur": int(gpu_cdev_cur),
        "gpu_cdev_max": int(gpu_cdev_max),
    }


def _perf_state_game_running() -> bool:
    txt = _read_text(ARMADA_PERF_STATE)
    if not txt:
        return False
    low = txt.lower()
    return ("game" in low or "steam:" in low) and "normal" not in low and "idle" not in low


class Plugin:
    config: Dict[str, Any]
    _game_running_ui: bool
    _game_appid: str
    _game_name: str
    _game_exit_ts: float
    _auto_bypass_active: bool
    _watch_task: Optional[asyncio.Task]
    _last_applied: Optional[tuple]
    _last_thermals_applied: Optional[tuple]

    async def _main(self):
        self.config = dict(DEFAULT_CONFIG)
        self._game_running_ui = False
        self._game_appid = ""
        self._game_name = ""
        self._game_exit_ts = 0.0
        self._auto_bypass_active = False
        self._watch_task = None
        self._last_applied = None
        self._last_thermals_applied = None

        self._load_config()
        # Ensure start threshold is 0 when limit is 100 so SteamOS native slider works 55-99%
        self._apply_hardware_policy(force=True)
        self._apply_thermal_limits(force=True)
        self._watch_task = asyncio.create_task(self._watchdog())
        print("armada-nabu-power: initialized", flush=True)

    async def _unload(self):
        if self._watch_task:
            self._watch_task.cancel()
            try:
                await self._watch_task
            except asyncio.CancelledError:
                pass
            self._watch_task = None
        # Release temporary game auto-bypass on unload while keeping user's charge & thermal limits
        if self._auto_bypass_active and not self.config.get("manual_bypass"):
            self._auto_bypass_active = False
            self._apply_hardware_policy(force=True)

    def _load_config(self) -> None:
        try:
            if CONFIG_PATH.is_file():
                raw = json.loads(CONFIG_PATH.read_text(encoding="utf-8"))
                if isinstance(raw, dict):
                    self.config["manual_bypass"] = bool(raw.get("manual_bypass", False))
                    self.config["auto_bypass_in_games"] = bool(raw.get("auto_bypass_in_games", False))
                    lim = int(raw.get("charge_limit", 100))
                    if lim != 100:
                        lim = max(55, min(95, lim))
                    self.config["charge_limit"] = lim
                    gpu_l = int(raw.get("gpu_temp_limit_c", GPU_TEMP_DEFAULT_C))
                    cpu_l = int(raw.get("cpu_temp_limit_c", CPU_TEMP_DEFAULT_C))
                    self.config["gpu_temp_limit_c"] = max(GPU_TEMP_MIN_C, min(GPU_TEMP_MAX_C, gpu_l))
                    self.config["cpu_temp_limit_c"] = max(CPU_TEMP_MIN_C, min(CPU_TEMP_MAX_C, cpu_l))
        except Exception as exc:
            print(f"armada-nabu-power: config load error: {exc}", flush=True)

    def _save_config(self) -> None:
        try:
            CONFIG_DIR.mkdir(parents=True, exist_ok=True)
            tmp = CONFIG_PATH.with_suffix(".tmp")
            tmp.write_text(json.dumps(self.config, indent=2) + "\n", encoding="utf-8")
            os.replace(tmp, CONFIG_PATH)
        except Exception as exc:
            print(f"armada-nabu-power: config save error: {exc}", flush=True)

    def _set_thresholds(self, start: int, end: int) -> bool:
        p_start = BAT_PSY / "charge_control_start_threshold"
        p_end = BAT_PSY / "charge_control_end_threshold"
        if not p_end.exists():
            return False

        ok = _write_int(p_start, 0)
        ok = _write_int(p_end, end) and ok
        if start > 0 and start < end:
            ok = _write_int(p_start, start) and ok
        return ok

    def _apply_thermal_limits(self, force: bool = False) -> None:
        gpu_c = max(GPU_TEMP_MIN_C, min(GPU_TEMP_MAX_C, int(self.config.get("gpu_temp_limit_c", GPU_TEMP_DEFAULT_C))))
        cpu_c = max(CPU_TEMP_MIN_C, min(CPU_TEMP_MAX_C, int(self.config.get("cpu_temp_limit_c", CPU_TEMP_DEFAULT_C))))
        target = (gpu_c, cpu_c)
        if not force and self._last_thermals_applied == target:
            return

        gpu_tz, cpu_tzs = _discover_thermal_zones()
        gpu_ok = True
        cpu_ok = True
        if gpu_tz is not None:
            gpu_hot = min(gpu_c + 3, 95)
            gpu_ok = _set_zone_trips(gpu_tz, gpu_c * 1000, gpu_hot * 1000)
        cpu_stage2 = min(cpu_c + 5, 98)
        for tz in cpu_tzs:
            cpu_ok = _set_zone_trips(tz, cpu_c * 1000, cpu_stage2 * 1000) and cpu_ok

        if gpu_ok and cpu_ok:
            self._last_thermals_applied = target
            print(
                f"armada-nabu-power: thermals applied -> GPU={gpu_c}C (hot {min(gpu_c+3,95)}C), "
                f"CPU={cpu_c}C (stage2 {cpu_stage2}C, {len(cpu_tzs)} zones)",
                flush=True,
            )

    def _desired_mode(self) -> tuple:
        manual = bool(self.config.get("manual_bypass", False))
        auto_en = bool(self.config.get("auto_bypass_in_games", False))
        limit = int(self.config.get("charge_limit", 100))
        if limit != 100:
            limit = max(55, min(95, limit))

        cap = _read_int(BAT_PSY / "capacity", 50)
        usb_on = _read_int(USB_PSY / "online", 0) == 1
        in_game = self._game_running_ui or _perf_state_game_running()

        now = time.monotonic()
        if auto_en:
            if in_game:
                self._game_exit_ts = 0.0
                if usb_on and cap >= AUTO_BYPASS_MIN_SOC:
                    self._auto_bypass_active = True
                elif cap < BYPASS_END_SOC:
                    self._auto_bypass_active = False
            else:
                if self._auto_bypass_active:
                    if self._game_exit_ts == 0.0:
                        self._game_exit_ts = now
                    elif (now - self._game_exit_ts) >= AUTO_BYPASS_EXIT_DELAY_S:
                        self._auto_bypass_active = False
                        self._game_exit_ts = 0.0
        else:
            self._auto_bypass_active = False
            self._game_exit_ts = 0.0

        if manual:
            return ("manual_bypass", 0, BYPASS_END_SOC)
        if self._auto_bypass_active:
            return ("auto_bypass", 0, BYPASS_END_SOC)
        if limit < 100:
            return ("charge_limit", max(20, limit - 5), limit)
        return ("normal", 0, 100)

    def _apply_hardware_policy(self, force: bool = False) -> None:
        mode, start, end = self._desired_mode()
        target = (start, end)
        if force or self._last_applied != target:
            if self._set_thresholds(start, end):
                self._last_applied = target
                print(
                    f"armada-nabu-power: mode={mode} -> start={start}% end={end}%",
                    flush=True,
                )

    async def _watchdog(self):
        while True:
            try:
                self._apply_hardware_policy(force=False)
            except Exception as exc:
                print(f"armada-nabu-power: watchdog error: {exc}", flush=True)
            await asyncio.sleep(2.0)

    def _build_state(self) -> Dict[str, Any]:
        mode, _tgt_start, _tgt_end = self._desired_mode()
        cap = _read_int(BAT_PSY / "capacity", 0)
        bat_i_ua = _read_int(BAT_PSY / "current_now", 0)
        bat_v_uv = _read_int(BAT_PSY / "voltage_now", 0)
        bat_p_uw = _read_int(BAT_PSY / "power_now", 0)
        bat_t_deci = _read_int(BAT_PSY / "temp", 0)
        bat_status = _read_text(BAT_PSY / "status", "Unknown")
        cur_start = _read_int(BAT_PSY / "charge_control_start_threshold", 0)
        cur_end = _read_int(BAT_PSY / "charge_control_end_threshold", 100)

        usb_on = _read_int(USB_PSY / "online", 0) == 1
        usb_v_uv = _read_int(USB_PSY / "voltage_now", 0)
        usb_i_ua = _read_int(USB_PSY / "current_now", 0)
        usb_icl_ua = _read_int(USB_PSY / "input_current_limit", 0)
        usb_type_raw = _read_text(USB_PSY / "usb_type", "")

        tcpm = _find_tcpm_psy()
        tcpm_on = _read_int(tcpm / "online", 0) if tcpm else 0
        tcpm_v_uv = _read_int(tcpm / "voltage_now", 0) if tcpm else 0
        tcpm_i_ua = _read_int(tcpm / "current_now", 0) if tcpm else 0
        tcpm_type_raw = _read_text(tcpm / "usb_type", "") if tcpm else ""

        def _active_tag(raw: str) -> str:
            if "[" in raw and "]" in raw:
                return raw.split("[", 1)[1].split("]", 1)[0]
            return raw.strip()

        proto = _active_tag(tcpm_type_raw) if tcpm_on > 0 else ""
        if tcpm_on == 2:
            proto = "PD PPS"
        elif proto in ("", "C"):
            proto = _active_tag(usb_type_raw) or ("USB-C" if usb_on else "")

        disp_usb_v = round((usb_v_uv if usb_v_uv > 0 else tcpm_v_uv) / 1e6, 2)
        disp_usb_a = round(usb_i_ua / 1e6, 2) if usb_i_ua > 0 else 0.0
        disp_icl_a = round((usb_icl_ua if usb_icl_ua > 0 else tcpm_i_ua) / 1e6, 2)

        reg1042 = _read_reg_1042()
        hw_charge_held = (reg1042 is not None and (reg1042 & 1) == 0) or (
            usb_on and cur_end < 100 and cap >= cur_end
        )

        thermals = _read_thermals()
        gpu_mhz = round(_read_int(GPU_DEVFREQ / "cur_freq", 0) / 1e6)
        gpu_gov = _read_text(GPU_DEVFREQ / "governor", "")

        # Linux power_supply convention on qcom_bms: positive = charging, negative = discharging
        bat_w_signed = round(
            (bat_p_uw / 1e6) if bat_p_uw != 0 else ((bat_v_uv * bat_i_ua) / 1e12),
            1,
        )
        usb_w = round((usb_v_uv * usb_i_ua) / 1e12, 1) if (usb_v_uv > 0 and usb_i_ua > 0) else 0.0

        return {
            "manual_bypass": bool(self.config["manual_bypass"]),
            "auto_bypass_in_games": bool(self.config["auto_bypass_in_games"]),
            "charge_limit": int(self.config["charge_limit"]),
            "gpu_temp_limit_c": int(thermals["gpu_limit_c"]),
            "cpu_temp_limit_c": int(thermals["cpu_limit_c"]),
            "effective_mode": mode,
            "hw_bypass_active": bool(usb_on and hw_charge_held),
            "reg_1042": reg1042,
            "threshold_start": cur_start,
            "threshold_end": cur_end,
            "game_running": bool(self._game_running_ui or _perf_state_game_running()),
            "game_name": self._game_name,
            "battery": {
                "capacity": cap,
                "temp_c": round(bat_t_deci / 10.0, 1),
                "current_ma": round(bat_i_ua / 1000.0),
                "voltage_v": round(bat_v_uv / 1e6, 2),
                "power_w": bat_w_signed,
                "status": bat_status,
            },
            "usb": {
                "online": usb_on,
                "voltage_v": disp_usb_v,
                "current_a": disp_usb_a,
                "icl_a": disp_icl_a,
                "power_w": usb_w,
                "protocol": proto,
            },
            "soc": {
                "gpu_temp_c": thermals["gpu_temp_c"],
                "gpu_limit_c": thermals["gpu_limit_c"],
                "gpu_cdev_cur": thermals["gpu_cdev_cur"],
                "gpu_cdev_max": thermals["gpu_cdev_max"],
                "gpu_mhz": gpu_mhz,
                "gpu_gov": gpu_gov,
                "cpu_temp_c": thermals["cpu_temp_c"],
                "cpu_limit_c": thermals["cpu_limit_c"],
                "pmic_temp_c": thermals["pmic_temp_c"],
            },
        }

    # --- RPC methods exposed to Decky frontend ---

    async def get_state(self) -> Dict[str, Any]:
        return self._build_state()

    async def set_game_context(
        self, running: bool, appid: str = "", name: str = ""
    ) -> Dict[str, Any]:
        self._game_running_ui = bool(running)
        self._game_appid = str(appid or "")
        self._game_name = str(name or "")
        self._apply_hardware_policy(force=False)
        return self._build_state()

    async def set_manual_bypass(self, enabled: bool) -> Dict[str, Any]:
        self.config["manual_bypass"] = bool(enabled)
        self._save_config()
        self._apply_hardware_policy(force=True)
        await asyncio.sleep(0.35)
        return self._build_state()

    async def set_auto_bypass(self, enabled: bool) -> Dict[str, Any]:
        self.config["auto_bypass_in_games"] = bool(enabled)
        if not enabled:
            self._auto_bypass_active = False
            self._game_exit_ts = 0.0
        self._save_config()
        self._apply_hardware_policy(force=True)
        await asyncio.sleep(0.2)
        return self._build_state()

    async def set_charge_limit(self, limit: int) -> Dict[str, Any]:
        lim = int(limit)
        if lim >= 100:
            lim = 100
        else:
            lim = max(55, min(95, lim))
        self.config["charge_limit"] = lim
        self._save_config()
        self._apply_hardware_policy(force=True)
        await asyncio.sleep(0.2)
        return self._build_state()

    async def set_gpu_temp_limit(self, temp_c: int) -> Dict[str, Any]:
        val = max(GPU_TEMP_MIN_C, min(GPU_TEMP_MAX_C, int(temp_c)))
        self.config["gpu_temp_limit_c"] = val
        self._save_config()
        self._apply_thermal_limits(force=True)
        return self._build_state()

    async def set_cpu_temp_limit(self, temp_c: int) -> Dict[str, Any]:
        val = max(CPU_TEMP_MIN_C, min(CPU_TEMP_MAX_C, int(temp_c)))
        self.config["cpu_temp_limit_c"] = val
        self._save_config()
        self._apply_thermal_limits(force=True)
        return self._build_state()

    async def set_thermal_preset(self, gpu_c: int, cpu_c: int) -> Dict[str, Any]:
        self.config["gpu_temp_limit_c"] = max(GPU_TEMP_MIN_C, min(GPU_TEMP_MAX_C, int(gpu_c)))
        self.config["cpu_temp_limit_c"] = max(CPU_TEMP_MIN_C, min(CPU_TEMP_MAX_C, int(cpu_c)))
        self._save_config()
        self._apply_thermal_limits(force=True)
        return self._build_state()
