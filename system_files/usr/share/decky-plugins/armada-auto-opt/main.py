"""
Armada Auto-Optimizer — Decky Loader Backend (root)

Wraps /usr/libexec/armada/armada-game-opt to provide:
  - Hardware & installed Proton capability inspection
  - Full library scan with PE/ELF engine/API detection & conflict analysis
  - Per-game & global auto-optimizer settings (mode, resolution, conflict blockers)
  - One-tap per-game or full-library optimization (game-tweaks.json, Steam CEF
    CompatTool & LaunchOptions cleanup, Vela GPU-fallback removal, Gamescope
    coalesced 32x4 Linear scaler, safe in-game config tuning with .orig.bak)
  - Live DRM GPU (game vs Gamescope) & Big/Prime CPU bottleneck telemetry
"""

import asyncio
import importlib.machinery
import importlib.util
import sys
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

    async def _main(self):
        self._opt = _load_opt_module()
        self._lock = asyncio.Lock()
        # Warm up hardware cache once on startup so launch.sh stays <25ms
        try:
            await asyncio.to_thread(self._opt.probe_hardware, True)
        except Exception as exc:
            print(f"armada-auto-opt: hw probe warning: {exc}", flush=True)
        print("armada-auto-opt: initialized", flush=True)

    async def _unload(self):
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
            gcfg = cfg.get("games", {}).get(str(g["appid"]), {})
            games.append({
                "analysis": an,
                "plan": plan,
                "user_mode": gcfg.get("mode", cfg.get("default_mode", "auto")),
                "user_resolution": gcfg.get("resolution", "auto"),
            })
        return {
            "config": cfg,
            "hardware": hw,
            "games": games,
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
                        "enabled", "auto_on_launch", "block_vela_without_npu",
                        "block_aparejo_mangohud", "prefer_coalesced_linear",
                        "sync_steam_compat",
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
    ) -> Dict[str, Any]:
        async with self._lock:
            def _do():
                res = self._opt.apply_plan(
                    str(appid),
                    mode_override=mode if mode in self._opt.VALID_MODES else None,
                    resolution_override=resolution if resolution else None,
                    apply_ingame_cfg=bool(apply_ingame_cfg),
                )
                state = self._build_full_state(False)
                # Ensure freshly-applied cleaned conflict status is reflected immediately
                for item in state["games"]:
                    if item["analysis"]["appid"] == str(appid):
                        item["analysis"] = res["analysis"]
                        item["plan"] = res["plan"]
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
