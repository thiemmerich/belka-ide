#!/usr/bin/env bash
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

find_lupdate() {
    if [[ -n "${LUPDATE:-}" ]]; then
        echo "$LUPDATE"
        return
    fi
    if command -v lupdate >/dev/null 2>&1; then
        command -v lupdate
        return
    fi
    if command -v brew >/dev/null 2>&1 && [[ -x "$(brew --prefix qt 2>/dev/null)/bin/lupdate" ]]; then
        echo "$(brew --prefix qt)/bin/lupdate"
        return
    fi
    for candidate in /usr/lib/qt6/bin/lupdate /usr/lib/qt6/libexec/lupdate; do
        if [[ -x "$candidate" ]]; then
            echo "$candidate"
            return
        fi
    done
    echo "lupdate não encontrado. Instale qt6-l10n-tools (apt) ou a formula qt (brew)." >&2
    exit 1
}

lupdate_bin="$(find_lupdate)"
cd "$root"
"$lupdate_bin" -no-obsolete -locations none src \
    -ts translations/belka_en.ts translations/belka_pt_BR.ts
echo "Traduções atualizadas em translations/."
