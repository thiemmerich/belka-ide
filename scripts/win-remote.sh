#!/usr/bin/env bash
# Envia a worktree atual para a maquina Windows, compila la e devolve o log.
# Uso: scripts/win-remote.sh [--test] [--clean]
set -euo pipefail

usage() {
    echo "Uso: BELKA_WIN_HOST=usuario@host scripts/win-remote.sh [--test] [--clean]"
    echo "  --test   roda o ctest depois do build"
    echo "  --clean  apaga a pasta de build remota (C:\\belka-build) e sai"
}

test_run=0
clean_only=0
for arg in "$@"; do
    case "$arg" in
        --test) test_run=1 ;;
        --clean) clean_only=1 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Opcao desconhecida: $arg" >&2; usage >&2; exit 2 ;;
    esac
done

if [[ -z "${BELKA_WIN_HOST:-}" ]]; then
    echo "BELKA_WIN_HOST nao definido. Exporte o destino ssh (usuario@host) da maquina Windows." >&2
    exit 2
fi

ssh_opts=(-o BatchMode=yes)
remote_root='C:\belka-build'
remote_src="$remote_root\\src"
remote_build="$remote_root\\build"

if [[ $clean_only -eq 1 ]]; then
    ssh "${ssh_opts[@]}" "$BELKA_WIN_HOST" "if exist $remote_root rmdir /s /q $remote_root"
    echo "Pasta remota apagada: $remote_root"
    exit 0
fi

root="$(git -C "$(dirname "${BASH_SOURCE[0]}")" rev-parse --show-toplevel)"
cd "$root"

ssh "${ssh_opts[@]}" "$BELKA_WIN_HOST" "if exist $remote_src rmdir /s /q $remote_src" </dev/null
git ls-files -co --exclude-standard \
    | tar -cf - -T - \
    | ssh "${ssh_opts[@]}" "$BELKA_WIN_HOST" "mkdir $remote_src & tar -xf - -C $remote_src"

prefix=""
if [[ $test_run -eq 1 ]]; then
    prefix="set BELKA_TEST=1&& "
fi

set +e
ssh "${ssh_opts[@]}" "$BELKA_WIN_HOST" "${prefix}cmd /c $remote_src\\scripts\\win-build.bat" </dev/null
status=$?
set -e

if [[ $status -eq 0 ]]; then
    echo "Build remoto OK ($remote_build)"
else
    echo "Build remoto falhou com codigo $status" >&2
fi
exit $status
