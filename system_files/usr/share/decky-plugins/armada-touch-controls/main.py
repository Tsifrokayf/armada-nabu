"""
Armada Touch Controls v4.0 — Decky Loader Backend (root)

Manages:
  - Built-in presets (Auto, Steam Deck Dual-Touchpad, Hybrid FPS Touch-Aim,
    FlatOut Pedals, Racing, Full, Shooter, Compact) & unlimited Custom Layouts
  - Full per-game saved profiles (layout, custom controls, opacity, scale,
    aim mode/sensitivity, trackpad L/R modes, floating stick, auto-menu)
  - Full-screen on-screen interactive visual layout editor (via C daemon IPC)
  - Steam-Input-style Online Community Layouts Database (browse by game +
    author Steam nickname, 1-tap download & apply, 1-tap online publish via
    GitHub Issues / custom relay / pre-filled QR link + ARMADA1 share codes)
"""

import asyncio
import base64
import json
import os
import re
import signal
import socket
import ssl
import subprocess
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import zlib
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

PLUGIN_DIR = Path(__file__).resolve().parent
OVERLAY_BIN = PLUGIN_DIR / "bin" / "armada-touch-overlay"
SOCK_PATH = "/run/armada-touch-controls.sock"
CUSTOM_LAYOUT_FILE = Path("/run/armada-touch-custom-layout.txt")
EDITED_LAYOUT_FILE = Path("/run/armada-touch-edited-layout.txt")
CURRENT_LAYOUT_FILE = Path("/run/armada-touch-current-layout.txt")

GITHUB_REPO = "Tsifrokayf/armada-nabu"
COMMUNITY_INDEX_URL = f"https://raw.githubusercontent.com/{GITHUB_REPO}/main/community-layouts/index.json"
COMMUNITY_ISSUES_API = f"https://api.github.com/repos/{GITHUB_REPO}/issues?labels=touch-layout&state=open&per_page=100"

VALID_PRESETS = (
    "auto", "steamdeck", "hybrid_fps", "kbd_fps", "kbd_rpg", "flatout",
    "racing", "full", "shooter", "compact",
)
CONCRETE_PRESETS = (
    "steamdeck", "hybrid_fps", "kbd_fps", "kbd_rpg", "flatout",
    "racing", "full", "shooter", "compact",
)
VALID_AIM_MODES = ("stick", "mouse")
VALID_TP_MODES = ("dpad", "scroll", "mouse", "stick_l", "stick_r")
VALID_KINDS = {
    "button", "pill", "key_rect", "stick_l", "stick_r", "dpad",
    "trigger_l", "trigger_r", "pedal_gas", "pedal_brake", "steer_l", "steer_r",
    "steam_guide", "steam_qam", "mode_toggle", "quick_hide",
    "trackpad_l", "trackpad_r", "aim_zone", "mouse_btn",
    "kbd_key", "wasd_pad",
}
VALID_BINDS = {
    "A", "B", "X", "Y", "LB", "RB", "VIEW", "MENU", "MODE",
    "L3", "R3", "MOUSE_L", "MOUSE_R", "MOUSE_M", "NONE",
    "K_W", "K_A", "K_S", "K_D", "K_Q", "K_E", "K_R", "K_F", "K_G", "K_C",
    "K_V", "K_X", "K_Z", "K_I", "K_M", "K_B", "K_T",
    "K_SPACE", "K_SHIFT", "K_CTRL", "K_ALT", "K_TAB", "K_ESC", "K_ENTER", "K_BS",
    "K_1", "K_2", "K_3", "K_4", "K_5", "K_6", "K_7", "K_8", "K_9", "K_0",
    "K_F1", "K_F2", "K_F3", "K_F4", "K_F5", "K_F6", "K_F7", "K_F8", "K_F9", "K_F10", "K_F11", "K_F12",
    "K_UP", "K_DOWN", "K_LEFT", "K_RIGHT",
}

# Curated Steam AppID -> layout preset mapping
APPID_PRESETS: Dict[str, str] = {
    "12360": "flatout", "2990": "flatout", "6220": "flatout",
    "201510": "flatout", "402130": "flatout", "228380": "flatout",
    "1551360": "flatout", "1293830": "flatout", "1222680": "flatout",
    "1846380": "flatout", "1238060": "flatout", "1262560": "flatout",
    "310560": "flatout", "690790": "flatout", "284160": "flatout",
    "244210": "flatout", "805550": "flatout", "635260": "flatout",
    "2225070": "flatout", "550320": "flatout",
    "379720": "hybrid_fps", "782330": "hybrid_fps", "220": "hybrid_fps",
    "70": "hybrid_fps", "730": "hybrid_fps", "1237970": "hybrid_fps",
    "976730": "hybrid_fps", "2096600": "hybrid_fps", "1091500": "hybrid_fps",
    "412020": "hybrid_fps", "286690": "hybrid_fps", "287390": "hybrid_fps",
    "4500": "hybrid_fps", "41700": "hybrid_fps", "1229490": "hybrid_fps",
    "550": "hybrid_fps", "620": "hybrid_fps",
    "367520": "compact", "504230": "compact", "588650": "compact",
    "1145360": "compact", "1145350": "compact", "268910": "compact",
    "105600": "compact", "413150": "compact", "2379780": "compact",
    "1794680": "compact", "1942280": "compact", "1057090": "compact",
    "646570": "compact", "774361": "compact", "250900": "compact",
}

STEAM_TAGS_RACING = {699, 1644, 1100687, 4102, 7622}
STEAM_TAGS_SHOOTER = {1663, 1774, 3814, 1023537, 1773}
STEAM_TAGS_COMPACT = {1625, 5379, 3871, 1628, 3798, 1716}
STEAM_TAGS_STRATEGY = {9, 1676, 1741, 1708, 4328, 12472}  # Strategy/RTS/Turn-based/City Builder -> Steam Deck trackpads!

RACING_KEYWORDS = (
    "flatout", "fouc", "wreckfest", "burnout", "need for speed", "nfs",
    "forza", "dirt", "rally", "grid ", "split/second", "asphalt",
    "trackmania", "assetto", "project cars", "beamng", "carx", "drift",
    "kart", "motorsport", "racing", "racer", "wrc", "f1 20", "f1 22",
    "f1 23", "f1 24", "f1 25", "gran turismo", "midnight club",
    "test drive", "horizon chase", "wipeout", "redout", "carmageddon",
    "the crew", "hotshot racing", "circuit superstars",
)
SHOOTER_KEYWORDS = (
    "doom", "quake", "half-life", "counter-strike", "cs2", "halo",
    "crysis", "metro ", "stalker", "s.t.a.l.k.e.r", "far cry",
    "borderlands", "titanfall", "apex legends", "bioshock", "wolfenstein",
    "call of duty", "battlefield", "payday", "left 4 dead", "portal",
    "ultrakill", "prodeus", "cyberpunk", "fallout", "warframe",
    "max payne", "resident evil", "dead space", "sniper", "serious sam",
    "dishonored", "prey", "atomic heart", "robocop", "deep rock",
)
COMPACT_KEYWORDS = (
    "hollow knight", "celeste", "dead cells", "hades", "cuphead",
    "stardew", "terraria", "balatro", "vampire survivors", "brotato",
    "binding of isaac", "gungeon", "katana zero", "shovel knight",
    "blasphemous", "slay the spire", "undertale", "deltarune", "sonic",
    "rayman", "limbo", "little nightmares", "super meat boy", "spelunky",
    "rain world", "animal well", "nine sols", "pizza tower", "castlevania",
    "ori and the", "mega man", "megaman",
)


def detect_layout_for_game(appid: str, name: str, tags: Optional[List[int]] = None) -> str:
    aid = str(appid or "").strip()
    if aid in APPID_PRESETS:
        return APPID_PRESETS[aid]
    low = f" {(name or '').lower()} "
    if any(k in low for k in RACING_KEYWORDS):
        return "flatout"
    if any(k in low for k in SHOOTER_KEYWORDS):
        return "hybrid_fps"
    if any(k in low for k in COMPACT_KEYWORDS):
        return "compact"
    if tags:
        tag_set = set()
        for t in tags:
            try:
                tag_set.add(int(t))
            except (TypeError, ValueError):
                pass
        if tag_set & STEAM_TAGS_RACING:
            return "flatout"
        if tag_set & STEAM_TAGS_SHOOTER:
            return "hybrid_fps"
        if tag_set & STEAM_TAGS_COMPACT:
            return "compact"
        if tag_set & STEAM_TAGS_STRATEGY:
            return "steamdeck"
    return "full"


def _settings_dir() -> Path:
    base = os.environ.get("DECKY_PLUGIN_SETTINGS_DIR")
    if base:
        return Path(base)
    for candidate in (
        Path("/var/home/armada/homebrew/settings/armada-touch-controls"),
        Path("/home/armada/homebrew/settings/armada-touch-controls"),
    ):
        if candidate.parent.exists():
            return candidate
    return Path("/etc/armada-touch-controls")


def _settings_path() -> Path:
    return _settings_dir() / "config.json"


def _ssl_context() -> ssl.SSLContext:
    """Decky Loader's PyInstaller Python lacks distro CA paths; load system CA bundle."""
    for ca in (
        "/etc/pki/tls/certs/ca-bundle.crt",
        "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
        "/etc/ssl/certs/ca-certificates.crt",
        "/etc/ssl/cert.pem",
    ):
        if os.path.isfile(ca):
            try:
                return ssl.create_default_context(cafile=ca)
            except Exception:
                pass
    return ssl.create_default_context()


def _detect_system_ru() -> bool:
    for var in ("LC_ALL", "LC_MESSAGES", "LANG"):
        val = (os.environ.get(var) or "").strip().lower()
        if val:
            return val.startswith("ru")
    try:
        lc = Path("/etc/locale.conf")
        if lc.is_file():
            for line in lc.read_text(encoding="utf-8", errors="ignore").splitlines():
                if line.startswith("LANG="):
                    val = line.split("=", 1)[1].strip().strip('"').lower()
                    if val:
                        return val.startswith("ru")
    except Exception:
        pass
    return False


def get_steam_persona_name() -> str:
    """Read the active logged-in Steam PersonaName from loginusers.vdf."""
    for p in (
        Path("/var/home/armada/.local/share/Steam/config/loginusers.vdf"),
        Path("/home/armada/.local/share/Steam/config/loginusers.vdf"),
    ):
        if not p.is_file():
            continue
        try:
            txt = p.read_text(encoding="utf-8", errors="ignore")
            blocks = re.findall(r'"\d{17}"\s*\{([^}]*)\}', txt, flags=re.S)
            fallback = ""
            for blk in blocks:
                m_name = re.search(r'"PersonaName"\s+"([^"]+)"', blk, flags=re.I)
                m_recent = re.search(r'"MostRecent"\s+"([^"]+)"', blk, flags=re.I)
                if m_name:
                    name = m_name.group(1).strip()
                    if not fallback:
                        fallback = name
                    if m_recent and m_recent.group(1).strip() == "1":
                        return name
            if fallback:
                return fallback
        except Exception:
            pass
    return "Armada Player"


def _read_gamescope_env() -> Dict[str, str]:
    env = os.environ.copy()
    env.setdefault("DISPLAY", ":0")
    gs_env = Path("/run/user/1000/gamescope-environment")
    if gs_env.is_file():
        try:
            for line in gs_env.read_text(encoding="utf-8", errors="ignore").splitlines():
                if "=" in line:
                    k, v = line.split("=", 1)
                    k = k.strip()
                    v = v.strip().strip('"').strip("'")
                    if k in ("DISPLAY", "GAMESCOPE_WAYLAND_DISPLAY", "XAUTHORITY") and v:
                        env[k] = v
        except OSError:
            pass
    if "XAUTHORITY" not in env:
        for p in sorted(Path("/run/user/1000").glob("xauth_*")):
            if p.is_file():
                env["XAUTHORITY"] = str(p)
                break
    return env


def sanitize_controls(raw_controls: Any) -> List[Dict[str, Any]]:
    """Validate and clamp a list of custom control definitions."""
    out: List[Dict[str, Any]] = []
    if not isinstance(raw_controls, list):
        return out
    for item in raw_controls[:48]:
        if not isinstance(item, dict):
            continue
        kind = str(item.get("kind", "button")).strip().lower()
        if kind not in VALID_KINDS:
            kind = "button"
        label = str(item.get("label", ""))[:20].replace("|", " ").replace("\n", " ").strip() or "BTN"
        bind = str(item.get("bind", "NONE")).strip().upper()
        if bind not in VALID_BINDS:
            bind = "NONE"
        try:
            nx = max(0.01, min(0.99, float(item.get("nx", 0.5))))
            ny = max(0.01, min(0.99, float(item.get("ny", 0.5))))
            nrx = max(0.012, min(0.49, float(item.get("nrx", 0.045))))
            nry = max(0.012, min(0.49, float(item.get("nry", 0.045))))
            accent = bool(item.get("accent", False))
            r = max(0.0, min(1.0, float(item.get("r", 0.0))))
            g = max(0.0, min(1.0, float(item.get("g", 0.0))))
            b = max(0.0, min(1.0, float(item.get("b", 0.0))))
            alpha = float(item.get("alpha", 0.0) or 0.0)
            if alpha < 0.20:
                alpha = 0.0
            elif alpha > 1.0:
                alpha = 1.0
            shape = int(item.get("shape", 0) or 0)
            if shape not in (0, 1, 2, 3, 4, 5):
                shape = 0
            toggle = bool(item.get("toggle", False))
        except (TypeError, ValueError):
            continue
        out.append({
            "kind": kind, "label": label, "bind": bind,
            "nx": round(nx, 4), "ny": round(ny, 4),
            "nrx": round(nrx, 4), "nry": round(nry, 4),
            "accent": accent, "r": round(r, 3), "g": round(g, 3), "b": round(b, 3),
            "alpha": round(alpha, 2), "shape": shape, "toggle": toggle,
        })
    return out


def parse_layout_pipe_file(path: Path) -> List[Dict[str, Any]]:
    controls: List[Dict[str, Any]] = []
    if not path.is_file():
        return controls
    try:
        for line in path.read_text(encoding="utf-8", errors="ignore").splitlines():
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split("|")
            if len(parts) < 11:
                continue
            controls.append({
                "kind": parts[0], "label": parts[1], "bind": parts[2],
                "nx": float(parts[3]), "ny": float(parts[4]),
                "nrx": float(parts[5]), "nry": float(parts[6]),
                "accent": int(parts[7]) != 0,
                "r": float(parts[8]), "g": float(parts[9]), "b": float(parts[10]),
                "alpha": float(parts[11]) if len(parts) >= 12 else 0.0,
                "shape": int(parts[12]) if len(parts) >= 13 else 0,
                "toggle": (int(parts[13]) != 0) if len(parts) >= 14 else False,
            })
    except Exception:
        pass
    return sanitize_controls(controls)


def write_layout_pipe_file(path: Path, controls: List[Dict[str, Any]]) -> bool:
    clean = sanitize_controls(controls)
    if not clean:
        return False
    lines = []
    for c in clean:
        lines.append(
            f"{c['kind']}|{c['label']}|{c['bind']}|"
            f"{c['nx']:.4f}|{c['ny']:.4f}|{c['nrx']:.4f}|{c['nry']:.4f}|"
            f"{1 if c['accent'] else 0}|{c['r']:.3f}|{c['g']:.3f}|{c['b']:.3f}|"
            f"{c.get('alpha', 0.0):.2f}|{int(c.get('shape', 0))}|{1 if c.get('toggle') else 0}"
        )
    tmp = path.with_suffix(".tmp")
    tmp.write_text("\n".join(lines) + "\n", encoding="utf-8")
    os.chmod(tmp, 0o666)
    tmp.replace(path)
    return True


def encode_share_code(payload: Dict[str, Any]) -> str:
    raw = json.dumps(payload, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    comp = zlib.compress(raw, level=9)
    return "ARMADA1:" + base64.urlsafe_b64encode(comp).decode("ascii").rstrip("=")


def decode_share_code(code: str) -> Optional[Dict[str, Any]]:
    s = (code or "").strip()
    if s.startswith("ARMADA1:"):
        s = s[8:].strip()
    if not s:
        return None
    pad = "=" * ((4 - len(s) % 4) % 4)
    try:
        raw = zlib.decompress(base64.urlsafe_b64decode(s + pad))
        data = json.loads(raw.decode("utf-8"))
        if isinstance(data, dict) and isinstance(data.get("controls"), list):
            return data
    except Exception:
        return None
    return None


DEFAULT_CONFIG: Dict[str, Any] = {
    "enabled": True,
    "auto_hide_gamepad": True,
    "floating_stick": True,
    "auto_menu_layout": True,
    "layout": "auto",
    "opacity": 0.62,
    "scale": 1.0,
    "aim_mode": "stick",
    "aim_sensitivity": 1.0,
    "trackpad_l_mode": "dpad",
    "trackpad_r_mode": "mouse",
    "hidden_games": {},     # { "<appid>": "<display_name>" }
    "game_layouts": {},     # legacy compat { "<appid>": "<preset>" }
    "game_profiles": {},    # { "<appid>": { "name", "layout", "opacity", "scale", "floating_stick", "auto_menu_layout", "aim_mode", "aim_sensitivity", "trackpad_l_mode", "trackpad_r_mode" } }
    "custom_layouts": {},   # { "<id>": { "id", "name", "appid", "game_name", "author", "description", "aim_mode", "aim_sensitivity", "trackpad_l_mode", "trackpad_r_mode", "controls": [...] } }
    "community_token": "",
    "community_api_url": "",
}


class OverlayManager:
    def __init__(self) -> None:
        self.cfg_path = _settings_path()
        self.cfg: Dict[str, Any] = self._load_config()
        self.proc: Optional[subprocess.Popen] = None
        self.active_appid: str = ""
        self.active_game_name: str = ""
        self.active_game_tags: List[int] = []
        self.has_game: bool = False
        self.preview: bool = False
        self.edit_mode: bool = False
        self.qam_open: bool = False
        self.lang_ru: bool = _detect_system_ru()
        self.steam_nick: str = get_steam_persona_name()
        self.last_status: Dict[str, Any] = {}
        self.last_edit_saved_seq: int = 0
        self._active_custom_id: str = ""
        self._community_cache: List[Dict[str, Any]] = []
        self._community_cache_ts: float = 0.0
        self._lock = threading.Lock()

    def _load_config(self) -> Dict[str, Any]:
        cfg = json.loads(json.dumps(DEFAULT_CONFIG))
        try:
            if self.cfg_path.is_file():
                raw = json.loads(self.cfg_path.read_text(encoding="utf-8"))
                if isinstance(raw, dict):
                    for k in ("enabled", "auto_hide_gamepad", "floating_stick", "auto_menu_layout"):
                        if k in raw:
                            cfg[k] = bool(raw[k])
                    lay = str(raw.get("layout", "auto"))
                    if lay in VALID_PRESETS or lay.startswith("custom:"):
                        cfg["layout"] = lay
                    if isinstance(raw.get("opacity"), (int, float)):
                        cfg["opacity"] = max(0.20, min(0.92, float(raw["opacity"])))
                    if isinstance(raw.get("scale"), (int, float)):
                        cfg["scale"] = max(0.75, min(1.30, float(raw["scale"])))
                    if raw.get("aim_mode") in VALID_AIM_MODES:
                        cfg["aim_mode"] = raw["aim_mode"]
                    if isinstance(raw.get("aim_sensitivity"), (int, float)):
                        cfg["aim_sensitivity"] = max(0.25, min(3.0, float(raw["aim_sensitivity"])))
                    if raw.get("trackpad_l_mode") in VALID_TP_MODES:
                        cfg["trackpad_l_mode"] = raw["trackpad_l_mode"]
                    if raw.get("trackpad_r_mode") in VALID_TP_MODES:
                        cfg["trackpad_r_mode"] = raw["trackpad_r_mode"]
                    if isinstance(raw.get("hidden_games"), dict):
                        cfg["hidden_games"] = {
                            str(k): str(v) for k, v in raw["hidden_games"].items() if str(k).strip()
                        }
                    if isinstance(raw.get("game_layouts"), dict):
                        cfg["game_layouts"] = {
                            str(k): str(v) for k, v in raw["game_layouts"].items()
                            if str(k).strip() and (v in CONCRETE_PRESETS or str(v).startswith("custom:"))
                        }
                    if isinstance(raw.get("game_profiles"), dict):
                        cfg["game_profiles"] = raw["game_profiles"]
                    if isinstance(raw.get("custom_layouts"), dict):
                        clean_cl: Dict[str, Any] = {}
                        for cid, cobj in raw["custom_layouts"].items():
                            if isinstance(cobj, dict) and sanitize_controls(cobj.get("controls")):
                                cobj["controls"] = sanitize_controls(cobj["controls"])
                                cobj["id"] = str(cid)
                                clean_cl[str(cid)] = cobj
                        cfg["custom_layouts"] = clean_cl
                    if isinstance(raw.get("community_token"), str):
                        cfg["community_token"] = raw["community_token"].strip()
                    if isinstance(raw.get("community_api_url"), str):
                        cfg["community_api_url"] = raw["community_api_url"].strip()
        except Exception as exc:
            print(f"armada-touch-controls: config load error: {exc}", flush=True)
        return cfg

    def _save_config(self) -> None:
        try:
            self.cfg_path.parent.mkdir(parents=True, exist_ok=True)
            tmp = self.cfg_path.with_suffix(".tmp")
            tmp.write_text(json.dumps(self.cfg, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
            tmp.replace(self.cfg_path)
        except Exception as exc:
            print(f"armada-touch-controls: config save error: {exc}", flush=True)

    def _cleanup_stale(self) -> None:
        if self.proc is not None:
            try:
                if self.proc.poll() is None:
                    self.proc.terminate()
                    self.proc.wait(timeout=1.5)
                else:
                    self.proc.wait(timeout=0.2)
            except Exception:
                try:
                    self.proc.kill()
                    self.proc.wait(timeout=0.5)
                except Exception:
                    pass
            self.proc = None
        try:
            subprocess.run(["pkill", "-TERM", "-f", "armada-touch-overlay"], check=False,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            for _ in range(15):
                chk = subprocess.run(["pgrep", "-f", "armada-touch-overlay"], check=False,
                                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                if chk.returncode != 0:
                    break
                time.sleep(0.05)
        except Exception:
            pass
        try:
            Path(SOCK_PATH).unlink(missing_ok=True)
        except Exception:
            pass

    def ensure_daemon(self) -> bool:
        if self.proc is not None and self.proc.poll() is None and Path(SOCK_PATH).exists():
            return True
        if not OVERLAY_BIN.is_file():
            print(f"armada-touch-controls: missing binary {OVERLAY_BIN}", flush=True)
            return False
        if not Path("/tmp/.X11-unix/X0").exists() and not Path("/run/user/1000/gamescope-environment").exists():
            return False
        self._cleanup_stale()
        env = _read_gamescope_env()
        try:
            self.proc = subprocess.Popen(
                [str(OVERLAY_BIN), SOCK_PATH],
                env=env,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            )
            for _ in range(40):
                if Path(SOCK_PATH).exists():
                    break
                if self.proc.poll() is not None:
                    self.proc.wait(timeout=0.2)
                    self.proc = None
                    return False
                time.sleep(0.05)
            return Path(SOCK_PATH).exists()
        except Exception as exc:
            print(f"armada-touch-controls: failed to spawn overlay: {exc}", flush=True)
            return False

    def _effective_settings(self) -> Dict[str, Any]:
        """Resolve effective settings by layering per-game saved profile over global defaults."""
        eff = {
            "opacity": float(self.cfg.get("opacity", 0.62)),
            "scale": float(self.cfg.get("scale", 1.0)),
            "floating_stick": bool(self.cfg.get("floating_stick", True)),
            "auto_menu_layout": bool(self.cfg.get("auto_menu_layout", True)),
            "aim_mode": str(self.cfg.get("aim_mode", "stick")),
            "aim_sensitivity": float(self.cfg.get("aim_sensitivity", 1.0)),
            "trackpad_l_mode": str(self.cfg.get("trackpad_l_mode", "dpad")),
            "trackpad_r_mode": str(self.cfg.get("trackpad_r_mode", "mouse")),
            "has_game_profile": False,
        }
        aid = self.active_appid
        if aid and aid in self.cfg.get("game_profiles", {}):
            prof = self.cfg["game_profiles"][aid]
            if isinstance(prof, dict):
                eff["has_game_profile"] = True
                for k in ("opacity", "scale", "floating_stick", "auto_menu_layout",
                          "aim_mode", "aim_sensitivity", "trackpad_l_mode", "trackpad_r_mode"):
                    if k in prof:
                        eff[k] = prof[k]
        return eff

    def _resolve_layout(self) -> Tuple[str, str, Optional[str]]:
        """Return (daemon_layout_name, ui_layout_key, custom_id_or_None)."""
        aid = self.active_appid
        chosen = ""
        if aid:
            prof = self.cfg.get("game_profiles", {}).get(aid)
            if isinstance(prof, dict) and prof.get("layout"):
                chosen = str(prof["layout"])
            elif aid in self.cfg.get("game_layouts", {}):
                chosen = str(self.cfg["game_layouts"][aid])
        if not chosen or chosen == "auto":
            global_lay = str(self.cfg.get("layout", "auto"))
            if global_lay != "auto":
                chosen = global_lay
            else:
                chosen = detect_layout_for_game(aid, self.active_game_name, self.active_game_tags)

        if chosen.startswith("custom:"):
            cid = chosen.split(":", 1)[1]
            cobj = self.cfg.get("custom_layouts", {}).get(cid)
            if isinstance(cobj, dict) and cobj.get("controls"):
                return ("custom", chosen, cid)
            chosen = "full"

        if chosen not in CONCRETE_PRESETS:
            chosen = "full"
        return (chosen, chosen, None)

    def _active_game_hidden(self) -> bool:
        if not self.active_appid:
            return False
        return self.active_appid in self.cfg.get("hidden_games", {})

    def _capture_edited_layout_if_saved(self, status: Dict[str, Any]) -> None:
        seq = int(status.get("edit_saved_seq", 0) or 0)
        if seq <= self.last_edit_saved_seq:
            return
        self.last_edit_saved_seq = seq
        self.edit_mode = False
        controls = parse_layout_pipe_file(EDITED_LAYOUT_FILE)
        if not controls:
            return
        aid = self.active_appid
        gname = self.active_game_name
        eff = self._effective_settings()
        if aid:
            cid = f"game_{aid}"
            cname = f"{gname or f'App {aid}'} (Custom)"
        else:
            cid = f"custom_{int(time.time())}"
            cname = f"Custom ({len(controls)})"
        self.cfg.setdefault("custom_layouts", {})[cid] = {
            "id": cid,
            "name": cname,
            "appid": aid,
            "game_name": gname,
            "author": self.steam_nick or get_steam_persona_name(),
            "description": "Created with Armada Visual Touch Editor",
            "aim_mode": eff["aim_mode"],
            "aim_sensitivity": eff["aim_sensitivity"],
            "trackpad_l_mode": eff["trackpad_l_mode"],
            "trackpad_r_mode": eff["trackpad_r_mode"],
            "controls": controls,
            "updated_at": int(time.time()),
        }
        if aid:
            prof = dict(self.cfg.setdefault("game_profiles", {}).get(aid, {}))
            prof["name"] = gname or prof.get("name", f"App {aid}")
            prof["layout"] = f"custom:{cid}"
            self.cfg["game_profiles"][aid] = prof
            self.cfg.setdefault("game_layouts", {})[aid] = f"custom:{cid}"
        else:
            self.cfg["layout"] = f"custom:{cid}"
        self._save_config()

    def send_state(self, reload_custom: bool = False, export_current: bool = False) -> Dict[str, Any]:
        with self._lock:
            return self._send_state_locked(reload_custom=reload_custom, export_current=export_current)

    def _send_state_locked(self, reload_custom: bool = False, export_current: bool = False) -> Dict[str, Any]:
        if not self.ensure_daemon():
            return self._merged_state(None)

        eff = self._effective_settings()
        daemon_lay, _, cid = self._resolve_layout()

        if daemon_lay == "custom" and cid:
            cobj = self.cfg.get("custom_layouts", {}).get(cid)
            if cobj and (reload_custom or cid != self._active_custom_id or not CUSTOM_LAYOUT_FILE.is_file()):
                write_layout_pipe_file(CUSTOM_LAYOUT_FILE, cobj.get("controls", []))
                self._active_custom_id = cid
                reload_custom = True

        lines = [
            f"enabled={1 if self.cfg.get('enabled', True) else 0}",
            f"auto_hide_gamepad={1 if self.cfg.get('auto_hide_gamepad', True) else 0}",
            f"floating_stick={1 if eff['floating_stick'] else 0}",
            f"auto_menu_layout={1 if eff['auto_menu_layout'] else 0}",
            f"preview={1 if self.preview else 0}",
            f"edit_mode={1 if self.edit_mode else 0}",
            f"game_hidden={1 if self._active_game_hidden() else 0}",
            f"steam_menu_open={1 if self.qam_open else 0}",
            f"has_game={1 if self.has_game else 0}",
            f"appid={self.active_appid}",
            f"lang_ru={1 if self.lang_ru else 0}",
            f"layout={daemon_lay}",
            f"opacity={eff['opacity']:.2f}",
            f"scale={eff['scale']:.2f}",
            f"aim_mode={eff['aim_mode']}",
            f"aim_sensitivity={float(eff['aim_sensitivity']):.2f}",
            f"trackpad_l_mode={eff['trackpad_l_mode']}",
            f"trackpad_r_mode={eff['trackpad_r_mode']}",
        ]
        if reload_custom:
            lines.append("reload_custom=1")
        if export_current:
            lines.append("export_current=1")
        payload = ("\n".join(lines) + "\n").encode("utf-8")

        try:
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
                s.settimeout(0.8)
                s.connect(SOCK_PATH)
                s.sendall(payload)
                chunks: List[bytes] = []
                while True:
                    data = s.recv(4096)
                    if not data:
                        break
                    chunks.append(data)
                    if b"\n" in data:
                        break
                raw = b"".join(chunks).decode("utf-8", errors="ignore").strip()
                if raw:
                    st = json.loads(raw.splitlines()[0])
                    if isinstance(st, dict):
                        self.last_status = st
                        if not st.get("edit_mode", False) and self.edit_mode:
                            self.edit_mode = False
                        self._capture_edited_layout_if_saved(st)
                        return self._merged_state(st)
        except Exception:
            pass
        return self._merged_state(self.last_status or None)

    def _merged_state(self, daemon_st: Optional[Dict[str, Any]]) -> Dict[str, Any]:
        eff = self._effective_settings()
        daemon_lay, ui_lay, _ = self._resolve_layout()
        detected = detect_layout_for_game(self.active_appid, self.active_game_name, self.active_game_tags)
        aid = self.active_appid
        active_game_layout = ""
        if aid:
            prof = self.cfg.get("game_profiles", {}).get(aid)
            if isinstance(prof, dict) and prof.get("layout"):
                active_game_layout = str(prof["layout"])
            elif aid in self.cfg.get("game_layouts", {}):
                active_game_layout = str(self.cfg["game_layouts"][aid])

        custom_summaries = []
        for cid, cobj in self.cfg.get("custom_layouts", {}).items():
            custom_summaries.append({
                "id": cid,
                "name": cobj.get("name", cid),
                "appid": cobj.get("appid", ""),
                "game_name": cobj.get("game_name", ""),
                "author": cobj.get("author", ""),
                "description": cobj.get("description", ""),
                "control_count": len(cobj.get("controls", [])),
            })

        res: Dict[str, Any] = {
            "enabled": bool(self.cfg.get("enabled", True)),
            "auto_hide_gamepad": bool(self.cfg.get("auto_hide_gamepad", True)),
            "floating_stick": bool(eff["floating_stick"]),
            "auto_menu_layout": bool(eff["auto_menu_layout"]),
            "layout": self.cfg.get("layout", "auto"),
            "effective_layout": ui_lay,
            "daemon_layout": daemon_lay,
            "detected_layout": detected,
            "active_game_layout": active_game_layout,
            "has_game_profile": bool(eff["has_game_profile"]),
            "opacity": float(eff["opacity"]),
            "scale": float(eff["scale"]),
            "aim_mode": str(eff["aim_mode"]),
            "aim_sensitivity": float(eff["aim_sensitivity"]),
            "trackpad_l_mode": str(eff["trackpad_l_mode"]),
            "trackpad_r_mode": str(eff["trackpad_r_mode"]),
            "preview": self.preview,
            "edit_mode": self.edit_mode,
            "hidden_games": dict(self.cfg.get("hidden_games", {})),
            "custom_layouts": custom_summaries,
            "active_appid": self.active_appid,
            "active_game_name": self.active_game_name,
            "active_game_hidden": self._active_game_hidden(),
            "steam_nick": self.steam_nick or get_steam_persona_name(),
            "has_community_token": bool(self.cfg.get("community_token")),
            "community_api_url": self.cfg.get("community_api_url", ""),
            "visible": False,
            "reason": "no_game",
            "in_menu_mode": False,
            "physical_gamepads": 0,
            "gamepad_name": "",
            "daemon_running": bool(self.proc is not None and self.proc.poll() is None),
        }
        if isinstance(daemon_st, dict):
            for k in (
                "visible", "reason", "physical_gamepads", "gamepad_name",
                "x11_focused_app", "screen_w", "screen_h", "pad_connected",
                "in_menu_mode", "cursor_visible", "edit_mode",
            ):
                if k in daemon_st:
                    res[k] = daemon_st[k]
        return res

    def update_config(self, patch: Dict[str, Any]) -> Dict[str, Any]:
        if not isinstance(patch, dict):
            return self.send_state()
        if "enabled" in patch:
            self.cfg["enabled"] = bool(patch["enabled"])
        if "auto_hide_gamepad" in patch:
            self.cfg["auto_hide_gamepad"] = bool(patch["auto_hide_gamepad"])
        if "preview" in patch:
            self.preview = bool(patch["preview"])
        if "edit_mode" in patch:
            self.edit_mode = bool(patch["edit_mode"])
            if self.edit_mode:
                self.preview = False
        if "layout" in patch:
            lay = str(patch["layout"])
            if lay in VALID_PRESETS or lay.startswith("custom:"):
                self.cfg["layout"] = lay

        # Settings that can be applied globally or directly into active game's saved profile
        aid = self.active_appid
        target_prof = self.cfg.get("game_profiles", {}).get(aid) if aid else None
        per_game_keys = (
            "floating_stick", "auto_menu_layout", "opacity", "scale",
            "aim_mode", "aim_sensitivity", "trackpad_l_mode", "trackpad_r_mode",
        )
        for k in per_game_keys:
            if k not in patch:
                continue
            val = patch[k]
            if k in ("floating_stick", "auto_menu_layout"):
                val = bool(val)
            elif k == "opacity":
                val = round(max(0.20, min(0.92, float(val))), 2)
            elif k == "scale":
                val = round(max(0.75, min(1.30, float(val))), 2)
            elif k == "aim_mode":
                if val not in VALID_AIM_MODES:
                    continue
            elif k == "aim_sensitivity":
                val = round(max(0.25, min(3.0, float(val))), 2)
            elif k in ("trackpad_l_mode", "trackpad_r_mode"):
                if val not in VALID_TP_MODES:
                    continue
            if isinstance(target_prof, dict):
                target_prof[k] = val
            else:
                self.cfg[k] = val

        self._save_config()
        return self.send_state()

    def set_game_hidden(self, appid: str, hidden: bool, name: str = "") -> Dict[str, Any]:
        aid = str(appid or "").strip()
        if aid:
            hg = self.cfg.setdefault("hidden_games", {})
            if hidden:
                hg[aid] = (name or self.active_game_name or f"App {aid}").strip()
            else:
                hg.pop(aid, None)
            self._save_config()
        return self.send_state()

    def set_game_layout(self, appid: str, layout: str) -> Dict[str, Any]:
        aid = str(appid or "").strip()
        lay = str(layout or "").strip()
        if aid:
            gl = self.cfg.setdefault("game_layouts", {})
            gp = self.cfg.setdefault("game_profiles", {})
            if not lay or lay == "auto":
                gl.pop(aid, None)
                if aid in gp and isinstance(gp[aid], dict):
                    gp[aid].pop("layout", None)
            elif lay in CONCRETE_PRESETS or lay.startswith("custom:"):
                gl[aid] = lay
                prof = dict(gp.get(aid, {}))
                prof["name"] = self.active_game_name or prof.get("name", f"App {aid}")
                prof["layout"] = lay
                # Apply custom layout's saved aim/trackpad defaults if present
                if lay.startswith("custom:"):
                    cobj = self.cfg.get("custom_layouts", {}).get(lay.split(":", 1)[1])
                    if isinstance(cobj, dict):
                        for k in ("aim_mode", "aim_sensitivity", "trackpad_l_mode", "trackpad_r_mode"):
                            if k in cobj:
                                prof[k] = cobj[k]
                gp[aid] = prof
            self._save_config()
        return self.send_state(reload_custom=True)

    def save_game_profile(self, appid: str, name: str = "") -> Dict[str, Any]:
        aid = str(appid or self.active_appid).strip()
        if not aid:
            return self.send_state()
        eff = self._effective_settings()
        _, ui_lay, _ = self._resolve_layout()
        self.cfg.setdefault("game_profiles", {})[aid] = {
            "name": (name or self.active_game_name or f"App {aid}").strip(),
            "layout": ui_lay,
            "opacity": eff["opacity"],
            "scale": eff["scale"],
            "floating_stick": eff["floating_stick"],
            "auto_menu_layout": eff["auto_menu_layout"],
            "aim_mode": eff["aim_mode"],
            "aim_sensitivity": eff["aim_sensitivity"],
            "trackpad_l_mode": eff["trackpad_l_mode"],
            "trackpad_r_mode": eff["trackpad_r_mode"],
        }
        self.cfg.setdefault("game_layouts", {})[aid] = ui_lay
        self._save_config()
        return self.send_state()

    def reset_game_profile(self, appid: str) -> Dict[str, Any]:
        aid = str(appid or self.active_appid).strip()
        if aid:
            self.cfg.setdefault("game_profiles", {}).pop(aid, None)
            self.cfg.setdefault("game_layouts", {}).pop(aid, None)
            self._save_config()
        return self.send_state()

    def delete_custom_layout(self, cid: str) -> Dict[str, Any]:
        cid = str(cid or "").strip()
        if cid:
            self.cfg.setdefault("custom_layouts", {}).pop(cid, None)
            key = f"custom:{cid}"
            if self.cfg.get("layout") == key:
                self.cfg["layout"] = "auto"
            for aid, lay in list(self.cfg.get("game_layouts", {}).items()):
                if lay == key:
                    self.cfg["game_layouts"].pop(aid, None)
            for aid, prof in list(self.cfg.get("game_profiles", {}).items()):
                if isinstance(prof, dict) and prof.get("layout") == key:
                    prof.pop("layout", None)
            self._save_config()
        return self.send_state()

    def open_editor(self) -> Dict[str, Any]:
        self.preview = False
        self.edit_mode = True
        return self.send_state()

    def close_editor(self) -> Dict[str, Any]:
        self.edit_mode = False
        return self.send_state()

    def set_game_context(
        self,
        appid: str,
        name: str,
        has_game: bool,
        qam_open: Optional[bool] = None,
        tags: Optional[List[int]] = None,
        lang_ru: Optional[bool] = None,
        steam_nick: Optional[str] = None,
    ) -> Dict[str, Any]:
        self.active_appid = str(appid or "").strip()
        self.active_game_name = str(name or "").strip()
        self.has_game = bool(has_game)
        if tags is not None and isinstance(tags, list):
            self.active_game_tags = tags
        if qam_open is not None:
            self.qam_open = bool(qam_open)
        if lang_ru is not None:
            self.lang_ru = bool(lang_ru)
        if steam_nick and str(steam_nick).strip():
            self.steam_nick = str(steam_nick).strip()
        return self.send_state()

    # ------------------------------------------------------------------
    # Online Community Layouts Database (Steam-Input-style per game!)
    # ------------------------------------------------------------------
    def _http_get_json(self, url: str, timeout: float = 8.0) -> Any:
        req = urllib.request.Request(
            url,
            headers={
                "User-Agent": "Armada-Touch-Controls/4.0",
                "Accept": "application/vnd.github+json, application/json",
            },
        )
        with urllib.request.urlopen(req, timeout=timeout, context=_ssl_context()) as resp:
            return json.loads(resp.read().decode("utf-8", errors="ignore"))

    def _parse_issue_layout(self, issue: Dict[str, Any]) -> Optional[Dict[str, Any]]:
        body = str(issue.get("body") or "")
        m = re.search(r"```json\s*(\{.*?\})\s*```", body, flags=re.S)
        data = None
        if m:
            try:
                data = json.loads(m.group(1))
            except Exception:
                data = None
        if not data:
            m2 = re.search(r"(ARMADA1:[A-Za-z0-9_\-]+)", body)
            if m2:
                data = decode_share_code(m2.group(1))
        if not isinstance(data, dict):
            return None
        controls = sanitize_controls(data.get("controls"))
        if not controls:
            return None
        reactions = issue.get("reactions") or {}
        votes = int(reactions.get("+1", 0) or 0)
        gh_user = (issue.get("user") or {}).get("login", "")
        return {
            "id": f"gh_{issue.get('number')}",
            "title": str(data.get("title") or issue.get("title") or "Community Layout")[:64],
            "description": str(data.get("description") or "")[:180],
            "appid": str(data.get("appid") or "0").strip(),
            "game_name": str(data.get("game_name") or "Universal")[:64],
            "author": str(data.get("author") or gh_user or "Steam Player")[:40],
            "base_preset": str(data.get("base_preset") or "custom"),
            "aim_mode": data.get("aim_mode") if data.get("aim_mode") in VALID_AIM_MODES else "stick",
            "aim_sensitivity": float(data.get("aim_sensitivity", 1.0) or 1.0),
            "trackpad_l_mode": data.get("trackpad_l_mode") if data.get("trackpad_l_mode") in VALID_TP_MODES else "dpad",
            "trackpad_r_mode": data.get("trackpad_r_mode") if data.get("trackpad_r_mode") in VALID_TP_MODES else "mouse",
            "controls": controls,
            "control_count": len(controls),
            "votes": votes,
            "source": "github_issue",
            "url": str(issue.get("html_url") or ""),
        }

    def fetch_community_layouts(self, force_refresh: bool = False) -> Dict[str, Any]:
        now = time.time()
        if not force_refresh and self._community_cache and (now - self._community_cache_ts) < 240:
            return {"ok": True, "layouts": self._community_cache, "cached": True}

        items: Dict[str, Dict[str, Any]] = {}
        errors: List[str] = []

        # 1. Curated + merged fast index (zero rate limits)
        try:
            idx = self._http_get_json(COMMUNITY_INDEX_URL, timeout=7.0)
            arr = idx.get("layouts", []) if isinstance(idx, dict) else (idx if isinstance(idx, list) else [])
            for raw in arr:
                if not isinstance(raw, dict):
                    continue
                controls = sanitize_controls(raw.get("controls"))
                if not controls:
                    continue
                lid = str(raw.get("id") or f"idx_{len(items)}")
                items[lid] = {
                    "id": lid,
                    "title": str(raw.get("title") or "Layout")[:64],
                    "description": str(raw.get("description") or "")[:180],
                    "appid": str(raw.get("appid") or "0").strip(),
                    "game_name": str(raw.get("game_name") or "Universal")[:64],
                    "author": str(raw.get("author") or "Armada Community")[:40],
                    "base_preset": str(raw.get("base_preset") or "custom"),
                    "aim_mode": raw.get("aim_mode") if raw.get("aim_mode") in VALID_AIM_MODES else "stick",
                    "aim_sensitivity": float(raw.get("aim_sensitivity", 1.0) or 1.0),
                    "trackpad_l_mode": raw.get("trackpad_l_mode") if raw.get("trackpad_l_mode") in VALID_TP_MODES else "dpad",
                    "trackpad_r_mode": raw.get("trackpad_r_mode") if raw.get("trackpad_r_mode") in VALID_TP_MODES else "mouse",
                    "controls": controls,
                    "control_count": len(controls),
                    "votes": int(raw.get("votes", 0) or 0),
                    "source": "curated",
                    "url": f"https://github.com/{GITHUB_REPO}",
                }
        except Exception as exc:
            errors.append(f"index: {exc}")

        # 2. Live player-uploaded GitHub Issues (label=touch-layout)
        try:
            issues = self._http_get_json(COMMUNITY_ISSUES_API, timeout=8.0)
            if isinstance(issues, list):
                for iss in issues:
                    if not isinstance(iss, dict) or "pull_request" in iss:
                        continue
                    parsed = self._parse_issue_layout(iss)
                    if parsed:
                        items[parsed["id"]] = parsed
        except Exception as exc:
            errors.append(f"issues: {exc}")

        # 3. Optional custom community server URL
        api_url = str(self.cfg.get("community_api_url") or "").strip().rstrip("/")
        if api_url:
            try:
                custom_data = self._http_get_json(f"{api_url}/layouts", timeout=6.0)
                arr = custom_data.get("layouts", []) if isinstance(custom_data, dict) else custom_data
                if isinstance(arr, list):
                    for raw in arr:
                        if not isinstance(raw, dict):
                            continue
                        controls = sanitize_controls(raw.get("controls"))
                        if not controls:
                            continue
                        lid = str(raw.get("id") or f"srv_{len(items)}")
                        items[lid] = {
                            "id": lid,
                            "title": str(raw.get("title") or "Layout")[:64],
                            "description": str(raw.get("description") or "")[:180],
                            "appid": str(raw.get("appid") or "0").strip(),
                            "game_name": str(raw.get("game_name") or "Universal")[:64],
                            "author": str(raw.get("author") or "Steam Player")[:40],
                            "base_preset": str(raw.get("base_preset") or "custom"),
                            "aim_mode": raw.get("aim_mode") if raw.get("aim_mode") in VALID_AIM_MODES else "stick",
                            "aim_sensitivity": float(raw.get("aim_sensitivity", 1.0) or 1.0),
                            "trackpad_l_mode": raw.get("trackpad_l_mode") if raw.get("trackpad_l_mode") in VALID_TP_MODES else "dpad",
                            "trackpad_r_mode": raw.get("trackpad_r_mode") if raw.get("trackpad_r_mode") in VALID_TP_MODES else "mouse",
                            "controls": controls,
                            "control_count": len(controls),
                            "votes": int(raw.get("votes", 0) or 0),
                            "source": "relay",
                            "url": api_url,
                        }
            except Exception as exc:
                errors.append(f"relay: {exc}")

        layouts_list = sorted(
            items.values(),
            key=lambda x: (0 if (self.active_appid and x["appid"] == self.active_appid) else 1, -x["votes"], x["game_name"].lower()),
        )
        # Strip raw controls in the list response? Keep controls small (~1.5 KB each) OR cache full internally
        self._community_cache = layouts_list
        self._community_cache_ts = now
        summary_list = [{k: v for k, v in x.items() if k != "controls"} for x in layouts_list]
        return {"ok": True, "layouts": summary_list, "errors": errors, "cached": False}

    def download_community_layout(self, layout_id: str, apply_to_appid: str = "") -> Dict[str, Any]:
        if not self._community_cache:
            self.fetch_community_layouts(force_refresh=True)
        entry = next((x for x in self._community_cache if x["id"] == layout_id), None)
        if not entry:
            return {"ok": False, "error": "Layout not found in community cache"}

        cid = f"comm_{re.sub(r'[^a-zA-Z0-9_-]', '_', layout_id)}"
        self.cfg.setdefault("custom_layouts", {})[cid] = {
            "id": cid,
            "name": f"{entry['title']} · {entry['author']}",
            "appid": entry["appid"],
            "game_name": entry["game_name"],
            "author": entry["author"],
            "description": entry["description"],
            "aim_mode": entry["aim_mode"],
            "aim_sensitivity": entry["aim_sensitivity"],
            "trackpad_l_mode": entry["trackpad_l_mode"],
            "trackpad_r_mode": entry["trackpad_r_mode"],
            "controls": entry["controls"],
            "updated_at": int(time.time()),
        }
        target_aid = str(apply_to_appid or self.active_appid or "").strip()
        if target_aid:
            prof = dict(self.cfg.setdefault("game_profiles", {}).get(target_aid, {}))
            prof["name"] = self.active_game_name or entry["game_name"] or f"App {target_aid}"
            prof["layout"] = f"custom:{cid}"
            prof["aim_mode"] = entry["aim_mode"]
            prof["aim_sensitivity"] = entry["aim_sensitivity"]
            prof["trackpad_l_mode"] = entry["trackpad_l_mode"]
            prof["trackpad_r_mode"] = entry["trackpad_r_mode"]
            self.cfg["game_profiles"][target_aid] = prof
            self.cfg.setdefault("game_layouts", {})[target_aid] = f"custom:{cid}"
        else:
            self.cfg["layout"] = f"custom:{cid}"
            self.cfg["aim_mode"] = entry["aim_mode"]
            self.cfg["aim_sensitivity"] = entry["aim_sensitivity"]
            self.cfg["trackpad_l_mode"] = entry["trackpad_l_mode"]
            self.cfg["trackpad_r_mode"] = entry["trackpad_r_mode"]
        self._save_config()
        st = self.send_state(reload_custom=True)
        return {"ok": True, "custom_id": cid, "state": st}

    def publish_community_layout(
        self,
        title: str,
        description: str = "",
        target_appid: str = "",
        target_game_name: str = "",
        author_nick: str = "",
    ) -> Dict[str, Any]:
        # Export active layout straight from the C daemon so built-in AND custom layouts serialize identically
        self.send_state(export_current=True)
        controls = parse_layout_pipe_file(CURRENT_LAYOUT_FILE)
        if not controls:
            _, _, cid = self._resolve_layout()
            if cid and cid in self.cfg.get("custom_layouts", {}):
                controls = sanitize_controls(self.cfg["custom_layouts"][cid].get("controls"))
        if not controls:
            return {"ok": False, "error": "No active layout controls to export (enable preview or start a game first)."}

        eff = self._effective_settings()
        daemon_lay, _, _ = self._resolve_layout()
        aid = str(target_appid if target_appid != "" else (self.active_appid or "0")).strip() or "0"
        gname = str(target_game_name or (self.active_game_name if aid != "0" else "Universal") or "Universal").strip()[:64]
        nick = str(author_nick or self.steam_nick or get_steam_persona_name()).strip()[:40]
        clean_title = str(title or f"{gname} Layout").strip()[:64]
        clean_desc = str(description or "").strip()[:180]

        payload = {
            "v": 1,
            "title": clean_title,
            "description": clean_desc,
            "appid": aid,
            "game_name": gname,
            "author": nick,
            "base_preset": daemon_lay,
            "aim_mode": eff["aim_mode"],
            "aim_sensitivity": round(float(eff["aim_sensitivity"]), 2),
            "trackpad_l_mode": eff["trackpad_l_mode"],
            "trackpad_r_mode": eff["trackpad_r_mode"],
            "controls": controls,
        }
        share_code = encode_share_code(payload)

        issue_title = f"[{gname} ({aid})] {clean_title} — by {nick}"
        issue_body = (
            f"**Game:** {gname} (`AppID: {aid}`)\n"
            f"**Author (Steam):** `{nick}`\n"
            f"**Mode:** `{daemon_lay}` · Aim: `{eff['aim_mode']}` ({eff['aim_sensitivity']}x) · "
            f"Trackpads: L=`{eff['trackpad_l_mode']}`, R=`{eff['trackpad_r_mode']}`\n"
            f"**Description:** {clean_desc or 'Custom Armada Touch Controls layout'}\n\n"
            f"### Share Code\n`{share_code}`\n\n"
            f"```json\n{json.dumps(payload, separators=(',', ':'), ensure_ascii=False)}\n```\n"
        )

        # Short pre-filled GitHub New Issue URL (uses share code so URL stays compact for QR/browser!)
        short_body = (
            f"**Game:** {gname} (`AppID: {aid}`)\n"
            f"**Author (Steam):** `{nick}`\n"
            f"**Description:** {clean_desc or 'Armada Touch Controls layout'}\n\n"
            f"{share_code}\n"
        )
        submit_url = (
            f"https://github.com/{GITHUB_REPO}/issues/new?"
            + urllib.parse.urlencode({
                "labels": "touch-layout",
                "title": issue_title,
                "body": short_body,
            })
        )

        # Path 1: Custom relay server if configured
        api_url = str(self.cfg.get("community_api_url") or "").strip().rstrip("/")
        if api_url:
            try:
                req = urllib.request.Request(
                    f"{api_url}/layouts",
                    data=json.dumps(payload).encode("utf-8"),
                    headers={"Content-Type": "application/json", "User-Agent": "Armada-Touch-Controls/4.0"},
                    method="POST",
                )
                with urllib.request.urlopen(req, timeout=10.0, context=_ssl_context()) as resp:
                    res_data = json.loads(resp.read().decode("utf-8", errors="ignore"))
                self._community_cache_ts = 0.0
                return {
                    "ok": True, "uploaded": True, "method": "relay",
                    "url": res_data.get("url", api_url),
                    "share_code": share_code, "submit_url": submit_url,
                }
            except Exception as exc:
                return {
                    "ok": False, "uploaded": False, "error": f"Relay upload failed: {exc}",
                    "share_code": share_code, "submit_url": submit_url,
                }

        # Path 2: Direct GitHub API publish if user configured a GitHub token
        token = str(self.cfg.get("community_token") or "").strip()
        if token:
            try:
                req = urllib.request.Request(
                    f"https://api.github.com/repos/{GITHUB_REPO}/issues",
                    data=json.dumps({
                        "title": issue_title,
                        "body": issue_body,
                        "labels": ["touch-layout"],
                    }).encode("utf-8"),
                    headers={
                        "Authorization": f"Bearer {token}",
                        "Accept": "application/vnd.github+json",
                        "Content-Type": "application/json",
                        "User-Agent": "Armada-Touch-Controls/4.0",
                    },
                    method="POST",
                )
                with urllib.request.urlopen(req, timeout=10.0, context=_ssl_context()) as resp:
                    res_data = json.loads(resp.read().decode("utf-8", errors="ignore"))
                self._community_cache_ts = 0.0
                return {
                    "ok": True, "uploaded": True, "method": "github_api",
                    "url": res_data.get("html_url", ""),
                    "share_code": share_code, "submit_url": submit_url,
                }
            except urllib.error.HTTPError as exc:
                err_txt = exc.read().decode("utf-8", errors="ignore")[:180]
                return {
                    "ok": False, "uploaded": False,
                    "error": f"GitHub API {exc.code}: {err_txt}",
                    "share_code": share_code, "submit_url": submit_url,
                }
            except Exception as exc:
                return {
                    "ok": False, "uploaded": False, "error": str(exc),
                    "share_code": share_code, "submit_url": submit_url,
                }

        # Path 3: Zero-token share code + pre-filled GitHub publish URL
        return {
            "ok": True,
            "uploaded": False,
            "method": "browser_submit",
            "share_code": share_code,
            "submit_url": submit_url,
        }

    def import_share_code(self, code: str, apply_to_appid: str = "") -> Dict[str, Any]:
        data = decode_share_code(code)
        if not data:
            return {"ok": False, "error": "Invalid ARMADA1 share code"}
        controls = sanitize_controls(data.get("controls"))
        if not controls:
            return {"ok": False, "error": "Share code contains no valid controls"}
        cid = f"imp_{int(time.time())}"
        author = str(data.get("author") or "Imported")[:40]
        title = str(data.get("title") or "Imported Layout")[:64]
        self.cfg.setdefault("custom_layouts", {})[cid] = {
            "id": cid,
            "name": f"{title} · {author}",
            "appid": str(data.get("appid") or "0"),
            "game_name": str(data.get("game_name") or ""),
            "author": author,
            "description": str(data.get("description") or "")[:180],
            "aim_mode": data.get("aim_mode") if data.get("aim_mode") in VALID_AIM_MODES else "stick",
            "aim_sensitivity": float(data.get("aim_sensitivity", 1.0) or 1.0),
            "trackpad_l_mode": data.get("trackpad_l_mode") if data.get("trackpad_l_mode") in VALID_TP_MODES else "dpad",
            "trackpad_r_mode": data.get("trackpad_r_mode") if data.get("trackpad_r_mode") in VALID_TP_MODES else "mouse",
            "controls": controls,
            "updated_at": int(time.time()),
        }
        target_aid = str(apply_to_appid or self.active_appid or "").strip()
        if target_aid:
            prof = dict(self.cfg.setdefault("game_profiles", {}).get(target_aid, {}))
            prof["name"] = self.active_game_name or str(data.get("game_name") or f"App {target_aid}")
            prof["layout"] = f"custom:{cid}"
            self.cfg["game_profiles"][target_aid] = prof
            self.cfg.setdefault("game_layouts", {})[target_aid] = f"custom:{cid}"
        else:
            self.cfg["layout"] = f"custom:{cid}"
        self._save_config()
        st = self.send_state(reload_custom=True)
        return {"ok": True, "custom_id": cid, "title": title, "author": author, "state": st}

    def set_community_settings(self, github_token: str = "", api_url: str = "") -> Dict[str, Any]:
        if github_token != "__KEEP__":
            self.cfg["community_token"] = str(github_token or "").strip()
        if api_url != "__KEEP__":
            self.cfg["community_api_url"] = str(api_url or "").strip()
        self._save_config()
        return self.send_state()

    def shutdown(self) -> None:
        if self.proc is not None and self.proc.poll() is None:
            try:
                self.proc.terminate()
                self.proc.wait(timeout=2.0)
            except Exception:
                try:
                    self.proc.kill()
                except Exception:
                    pass
        self.proc = None
        try:
            Path(SOCK_PATH).unlink(missing_ok=True)
        except Exception:
            pass


class Plugin:
    _mgr: OverlayManager
    _watchdog_task: Optional[asyncio.Task] = None
    _stopping: bool = False

    async def _main(self) -> None:
        self._stopping = False
        self._mgr = OverlayManager()
        await asyncio.to_thread(self._mgr.send_state)
        self._watchdog_task = asyncio.create_task(self._watchdog())
        print("armada-touch-controls: v4.0 initialized", flush=True)

    async def _watchdog(self) -> None:
        while not self._stopping:
            await asyncio.sleep(2.0)
            if self._stopping:
                break
            try:
                await asyncio.to_thread(self._mgr.send_state)
            except Exception as exc:
                print(f"armada-touch-controls: watchdog error: {exc}", flush=True)

    async def _unload(self) -> None:
        self._stopping = True
        if self._watchdog_task is not None:
            self._watchdog_task.cancel()
            try:
                await self._watchdog_task
            except BaseException:
                pass
        await asyncio.to_thread(self._mgr.shutdown)

    async def get_state(self) -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.send_state)

    async def update_config(self, patch: Dict[str, Any]) -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.update_config, patch)

    async def set_game_hidden(self, appid: str, hidden: bool, name: str = "") -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.set_game_hidden, appid, hidden, name)

    async def set_game_layout(self, appid: str, layout: str) -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.set_game_layout, appid, layout)

    async def save_game_profile(self, appid: str, name: str = "") -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.save_game_profile, appid, name)

    async def reset_game_profile(self, appid: str) -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.reset_game_profile, appid)

    async def delete_custom_layout(self, cid: str) -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.delete_custom_layout, cid)

    async def open_editor(self) -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.open_editor)

    async def close_editor(self) -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.close_editor)

    async def set_game_context(
        self,
        appid: str,
        name: str,
        has_game: bool,
        qam_open: Optional[bool] = None,
        tags: Optional[List[int]] = None,
        lang_ru: Optional[bool] = None,
        steam_nick: Optional[str] = None,
    ) -> Dict[str, Any]:
        return await asyncio.to_thread(
            self._mgr.set_game_context, appid, name, has_game, qam_open, tags, lang_ru, steam_nick
        )

    async def fetch_community_layouts(self, force_refresh: bool = False) -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.fetch_community_layouts, force_refresh)

    async def download_community_layout(self, layout_id: str, apply_to_appid: str = "") -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.download_community_layout, layout_id, apply_to_appid)

    async def publish_community_layout(
        self,
        title: str,
        description: str = "",
        target_appid: str = "",
        target_game_name: str = "",
        author_nick: str = "",
    ) -> Dict[str, Any]:
        return await asyncio.to_thread(
            self._mgr.publish_community_layout, title, description, target_appid, target_game_name, author_nick
        )

    async def import_share_code(self, code: str, apply_to_appid: str = "") -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.import_share_code, code, apply_to_appid)

    async def set_community_settings(self, github_token: str = "__KEEP__", api_url: str = "__KEEP__") -> Dict[str, Any]:
        return await asyncio.to_thread(self._mgr.set_community_settings, github_token, api_url)
