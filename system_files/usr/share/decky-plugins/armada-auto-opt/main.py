"""
Armada Auto-Optimizer — Decky Loader Backend (root)

Wraps /usr/libexec/armada/armada-game-opt to provide:
  - Hardware & installed Proton capability inspection
  - Full library scan with PE/ELF engine/API detection, conflict analysis,
    and NVIDIA-style in-game graphics config interaction-point discovery
  - Event-driven Linux inotify watcher on Steam's steamapps/ directory
    (0% CPU, 0 timers, 0 disk reads while idle or gaming — wakes ONLY when
    Steam writes/renames an appmanifest_*.acf file with StateFlags == 4)
  - Per-game & global auto-optimizer settings (mode, resolution, full manual
    overrides for Proton/FEX/DXVK/Gamescope/CPU/Turnip, individual in-game effects)
  - One-tap per-game or full-library optimization & safe .orig.bak restoration
  - Live DRM GPU (game vs Gamescope) & Big/Prime CPU bottleneck telemetry
"""

import asyncio
import ctypes
import importlib.machinery
import importlib.util
import os
import struct
import sys
import time
from pathlib import Path
from typing import Any, Dict, List, Optional

OPT_PATH = Path("/usr/libexec/armada/armada-game-opt")

# Linux inotify constants (arch-independent values on Linux ARM64/x86_64)
IN_CLOSE_WRITE = 0x00000008
IN_MOVED_TO    = 0x00000080
IN_NONBLOCK    = 0o0004000
IN_CLOEXEC     = 0o2000000
_INOTIFY_HDR   = struct.Struct("iIII")


def _load_opt_module():
    loader = importlib.machinery.SourceFileLoader("armada_game_opt_mod", str(OPT_PATH))
    spec = importlib.util.spec_from_loader(loader.name, loader)
    if spec is None:
        raise RuntimeError(f"Could not create module spec for {OPT_PATH}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[loader.name] = mod
    loader.exec_module(mod)
    return mod


def _open_steamapps_inotify(steamapps_dir: Path) -> Optional[int]:
    """Attach a non-blocking Linux inotify watch on steamapps/ (0 wakeups when idle)."""
    if not steamapps_dir.is_dir():
        return None
    try:
        libc = ctypes.CDLL("libc.so.6", use_errno=True)
        libc.inotify_init1.argtypes = [ctypes.c_int]
        libc.inotify_init1.restype = ctypes.c_int
        libc.inotify_add_watch.argtypes = [ctypes.c_int, ctypes.c_char_p, ctypes.c_uint32]
        libc.inotify_add_watch.restype = ctypes.c_int

        fd = libc.inotify_init1(IN_NONBLOCK | IN_CLOEXEC)
        if fd < 0:
            return None
        wd = libc.inotify_add_watch(
            fd,
            os.fsencode(str(steamapps_dir)),
            IN_CLOSE_WRITE | IN_MOVED_TO,
        )
        if wd < 0:
            os.close(fd)
            return None
        return fd
    except Exception:
        return None


class Plugin:
    _opt: Any
    _lock: asyncio.Lock
    _inotify_fd: Optional[int]
    _debounce_handle: Optional[asyncio.TimerHandle]
    _watcher_task: Optional[asyncio.Task]
    _recent_auto: List[Dict[str, Any]]

    async def _main(self):
        self._opt = _load_opt_module()
        self._lock = asyncio.Lock()
        self._inotify_fd = None
        self._debounce_handle = None
        self._watcher_task = None
        self._recent_auto = []

        # Warm up hardware cache once on startup so launch.sh stays <25ms
        try:
            await asyncio.to_thread(self._opt.probe_hardware, True)
        except Exception as exc:
            print(f"armada-auto-opt: hw probe warning: {exc}", flush=True)

        # Seed known library on first boot after upgrade
        try:
            await asyncio.to_thread(self._opt.check_and_optimize_new_games, True)
        except Exception as exc:
            print(f"armada-auto-opt: watcher init warning: {exc}", flush=True)

        # Zero-CPU event-driven watcher via kernel inotify on steamapps/
        steamapps = self._opt._find_steam_root() / "steamapps"
        fd = _open_steamapps_inotify(steamapps)
        if fd is not None:
            self._inotify_fd = fd
            loop = asyncio.get_running_loop()
            loop.add_reader(fd, self._on_inotify_readable)
            print(f"armada-auto-opt: initialized (event-driven inotify on {steamapps}, 0% idle CPU)", flush=True)
        else:
            # Rare fallback if steamapps doesn't exist yet: quiet mtime-only check every 300s
            self._watcher_task = asyncio.create_task(self._fallback_mtime_watcher(steamapps))
            print("armada-auto-opt: initialized (fallback 300s mtime watcher)", flush=True)

    async def _unload(self):
        if self._debounce_handle is not None:
            self._debounce_handle.cancel()
            self._debounce_handle = None
        if self._inotify_fd is not None:
            try:
                asyncio.get_running_loop().remove_reader(self._inotify_fd)
            except Exception:
                pass
            try:
                os.close(self._inotify_fd)
            except OSError:
                pass
            self._inotify_fd = None
        if self._watcher_task is not None:
            self._watcher_task.cancel()
            try:
                await self._watcher_task
            except asyncio.CancelledError:
                pass
            self._watcher_task = None

    def _on_inotify_readable(self) -> None:
        fd = self._inotify_fd
        if fd is None:
            return
        manifest_touched = False
        try:
            while True:
                buf = os.read(fd, 4096)
                if not buf:
                    break
                off = 0
                blen = len(buf)
                while off + _INOTIFY_HDR.size <= blen:
                    _wd, _mask, _cookie, name_len = _INOTIFY_HDR.unpack_from(buf, off)
                    off += _INOTIFY_HDR.size
                    raw_name = buf[off : off + name_len].rstrip(b"\x00")
                    off += name_len
                    if raw_name.startswith(b"appmanifest_") and raw_name.endswith(b".acf"):
                        manifest_touched = True
        except BlockingIOError:
            pass
        except OSError:
            return

        if not manifest_touched:
            return

        # Debounce 2.5s so bursts of Steam manifest writes coalesce into a single check
        loop = asyncio.get_running_loop()
        if self._debounce_handle is not None:
            self._debounce_handle.cancel()
        self._debounce_handle = loop.call_later(
            2.5,
            lambda: asyncio.create_task(self._run_new_game_check()),
        )

    async def _run_new_game_check(self) -> None:
        self._debounce_handle = None
        try:
            async with self._lock:
                res = await asyncio.to_thread(self._opt.check_and_optimize_new_games, False)
            opted = res.get("optimized") or []
            if opted:
                now = int(time.time())
                for item in opted:
                    self._recent_auto.insert(0, {
                        "appid": item.get("appid", ""),
                        "name": item.get("name", ""),
                        "ts": now,
                    })
                    print(
                        f"armada-auto-opt: auto-optimized new game {item.get('name')} ({item.get('appid')}): "
                        f"{item.get('actions')}",
                        flush=True,
                    )
                self._recent_auto = self._recent_auto[:5]
        except Exception as exc:
            print(f"armada-auto-opt: new-game check error: {exc}", flush=True)

    async def _fallback_mtime_watcher(self, steamapps: Path):
        last_mtime = 0
        while True:
            try:
                await asyncio.sleep(300)
                if not steamapps.is_dir():
                    continue
                mt = steamapps.stat().st_mtime_ns
                if mt != last_mtime:
                    last_mtime = mt
                    await self._run_new_game_check()
            except asyncio.CancelledError:
                break
            except Exception:
                pass

    def _build_full_state(self, force_scan: bool = False) -> Dict[str, Any]:
        cfg = self._opt.load_config()
        hw = self._opt.probe_hardware(force_refresh=force_scan)
        games: List[Dict[str, Any]] = []
        for g in self._opt.scan_installed_games():
            an = self._opt.analyze_game(
                g["appid"], g["name"], g["install_dir"], g["size_gb"], force_scan=force_scan
            )
            plan = self._opt.build_plan(an, cfg)
            ig = self._opt.discover_game_configs(g["appid"], g["install_dir"], g["name"])
            gcfg = cfg.get("games", {}).get(str(g["appid"]), {})
            games.append({
                "analysis": an,
                "plan": plan,
                "ingame_config": ig,
                "user_mode": gcfg.get("mode", cfg.get("default_mode", "auto")),
                "user_resolution": gcfg.get("resolution", "auto"),
                "manual": self._opt.sanitize_manual(gcfg.get("manual")),
            })
        return {
            "config": cfg,
            "hardware": hw,
            "games": games,
            "recent_auto": list(self._recent_auto),
        }

    # --- RPC methods exposed to Decky frontend ---

    async def get_state(self, force_scan: bool = False) -> Dict[str, Any]:
        async with self._lock:
            return await asyncio.to_thread(self._build_full_state, bool(force_scan))

    async def get_live_telemetry(self) -> Dict[str, Any]:
        return await asyncio.to_thread(self._opt.live_bottleneck_sample, 0.55)

    async def update_global_config(self, patch: Dict[str, Any]) -> Dict[str, Any]:
        async with self._lock:
            def _do():
                cfg = self._opt.load_config()
                if isinstance(patch, dict):
                    for k in (
                        "enabled", "auto_on_launch", "auto_optimize_new_games",
                        "block_vela_without_npu", "block_aparejo_mangohud",
                        "prefer_coalesced_linear", "sync_steam_compat",
                        "sync_steam_resolution",
                    ):
                        if k in patch:
                            cfg[k] = bool(patch[k])
                    if patch.get("default_mode") in self._opt.VALID_MODES:
                        cfg["default_mode"] = patch["default_mode"]
                self._opt.save_config(cfg)
                return self._build_full_state(False)
            return await asyncio.to_thread(_do)

    async def apply_game(
        self,
        appid: str,
        mode: Optional[str] = None,
        resolution: Optional[str] = None,
        apply_ingame_cfg: bool = True,
        manual: Optional[Dict[str, Any]] = None,
    ) -> Dict[str, Any]:
        async with self._lock:
            def _do():
                res = self._opt.apply_plan(
                    str(appid),
                    mode_override=mode if mode in self._opt.VALID_MODES else None,
                    resolution_override=resolution if resolution else None,
                    apply_ingame_cfg=bool(apply_ingame_cfg),
                    manual_override=manual if isinstance(manual, dict) else None,
                )
                state = self._build_full_state(False)
                for item in state["games"]:
                    if item["analysis"]["appid"] == str(appid):
                        item["analysis"] = res["analysis"]
                        item["plan"] = res["plan"]
                        if "ingame_config" in res:
                            item["ingame_config"] = res["ingame_config"]
                        break
                state["last_result"] = {
                    "appid": str(appid),
                    "actions": res.get("actions", []),
                }
                return state
            return await asyncio.to_thread(_do)

    async def apply_all(self) -> Dict[str, Any]:
        async with self._lock:
            def _do():
                res = self._opt.optimize_all_games()
                state = self._build_full_state(False)
                state["last_result"] = {
                    "appid": "all",
                    "count": res.get("count", 0),
                    "results": res.get("results", []),
                }
                return state
            return await asyncio.to_thread(_do)

    async def restore_game(self, appid: str) -> Dict[str, Any]:
        async with self._lock:
            def _do():
                res = self._opt.restore_game(str(appid))
                state = self._build_full_state(False)
                state["last_result"] = {
                    "appid": str(appid),
                    "actions": res.get("actions", []),
                }
                return state
            return await asyncio.to_thread(_do)
