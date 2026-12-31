#!/usr/bin/env bash
# Armada OS native launch hook (armada_launch_plugins) for Armada Auto-Optimizer.
# Runs automatically before every Steam game launch; never blocks startup on error.

APPID="${STEAM_COMPAT_APP_ID:-${SteamAppId:-${SteamGameId:-}}}"

if [ -n "$APPID" ] && [ "$APPID" != "0" ] && [ -x /usr/libexec/armada/armada-game-opt ]; then
    EXPORTS="$(/usr/libexec/armada/armada-game-opt launch-env "$APPID" 2>/dev/null || true)"
    if [ -n "$EXPORTS" ]; then
        eval "$EXPORTS" 2>/dev/null || true
    fi
fi

exec "$@"
