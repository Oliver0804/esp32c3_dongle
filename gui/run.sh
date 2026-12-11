#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

pick_python() {
    local candidates=(
        "$HOME/.espressif/python_env/idf5.5_py3.12_env/bin/python"
    )
    for py in "${candidates[@]}"; do
        if [[ -x "$py" ]] && "$py" -c "import serial" 2>/dev/null; then
            echo "$py"
            return 0
        fi
    done

    for py in "$HOME"/.espressif/python_env/*/bin/python; do
        if [[ -x "$py" ]] && "$py" -c "import serial" 2>/dev/null; then
            echo "$py"
            return 0
        fi
    done

    if command -v python3 >/dev/null 2>&1 && python3 -c "import serial" 2>/dev/null; then
        command -v python3
        return 0
    fi

    return 1
}

if ! PY_BIN="$(pick_python)"; then
    echo "找不到含有 pyserial 的 Python 環境，請先執行：pip install pyserial" >&2
    exit 1
fi

exec "$PY_BIN" "$SCRIPT_DIR/server.py" "$@"
