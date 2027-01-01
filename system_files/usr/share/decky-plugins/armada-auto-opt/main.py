"""
Armada Auto-Optimizer — Decky Loader Backend (root)

Wraps /usr/libexec/armada/armada-game-opt to provide:
  - Hardware & installed Proton capability inspection
  - Full library scan with PE/ELF engine/API detection, conflict analysis,
    and NVIDIA-style in-game graphics config interaction-point discovery
  - Background watcher that automatically detects & optimizes newly installed
    Steam games (StateFlags == 4) every 20 seconds
  - Per-game & global auto-optimizer settings (mode, resolution, full manual
    overrides for Proton/FEX/DXVK/Gamescope/CPU/Turnip, individual in-game effects)
  - One-tap per-game or full-library optimization & safe .orig.bak restoration
  - Live DRM GPU (game vs Gamescope) & Big/Prime CPU bottleneck telemetry
"""

import asyncio
import importlib.machinery
import importlib.util
import sys
import time
from pathlib import Path
from typing import Any, Dict, List, Optional

OPT_PATH = Path("/usr/libexec/armada/armada-game-opt")


def _load_opt_module():
    loader = importlib.machinery.SourceFileLoader("armada_game_opt_mod", str(OPT_PATH))
    spec = importlib.util.spec_from_loader(loader.name, loader)
    if spec is None:
        raise RuntimeError(f"Could not create module spec for {OPT_PATH}")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[loader.name] = mod
    loader.exec_module(mod)
    return mod


class Plugin:
    _opt: Any
    _lock: asyncio.Lock
    _watcher_task: Optional[asyncio.Task]
    _recent_auto: List[Dict[str, Any]]

    async def _main(self):
        self._opt = _load_opt_module()
        self._lock = asyncio.Lock()
        self._watcher_task = None
        self._recent_auto = []
        # Warm up hardware cache once on startup so launch.sh stays <25ms
        try:
            await asyncio.to_thread(self._opt.probe_hardware, True)
        except Exception as exc:
            print(f"armada-auto-opt: hw probe warning: {exc}", flush=True)
        # Seed known library on first boot after upgrade & launch background watcher
        try:
            await asyncio.to_thread(self._opt.check_and_optimize_new_games, True)
        except Exception as exc:
            print(f"armada-auto-opt: watcher init warning: {exc}", flush=True)
        self._watcher_task = asyncio.create_task(self._new_game_watcher())
        print("armada-auto-opt: initialized (with new-game auto-optimizer watcher)", flush=True)

    async def _unload(self):
        if self._watcher_task is not None:
            self._watcher_task.cancel()
            try:
                await self._watcher_task
            except asyncio.CancelledError:
                pass
            self._watcher_task = None

    async def _new_game_watcher(self):
        while True:
            try:
                await asyncio.sleep(20)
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
            except asyncio.CancelledError:
                break
            except Exception as exc:
                print(f"armada-auto-opt: watcher error: {exc}", flush=True)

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
