#!/bin/bash
# Atajo para vita-agent (WSL). Una sola orden a la vez. Ruta del lanzador en tools/local.env (no se sube a git)
cd "$(dirname "$0")/.."; . tools/local.env
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu -- bash "$VITA_AGENT_SCRIPT" "$@" 2>&1 | tr -d '\0' | grep -v 'systemd user session'
